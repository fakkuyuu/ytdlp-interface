#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <optional>
#include <cerrno>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "json.hpp"

#ifdef _WIN32
#include <windows.h>
#include <chrono>
#include <thread>
#endif

namespace queue_storage
{
	namespace fs = std::filesystem;
	using nlohmann::json;

	inline bool save_row(std::string_view status, bool keep_done)
	{
		return status != "done" || keep_done;
	}

	enum class startup_action { restore, restore_done, omit };

	// A crash can leave only the completion marker. A missing cache can leave only the index.
	inline startup_action startup_row(bool keep_done, bool saved_done, bool marked_done)
	{
		if(!saved_done && !marked_done) return startup_action::restore;
		return keep_done ? startup_action::restore_done : startup_action::omit;
	}

	inline std::mutex error_mutex;
	inline std::string first_error;

	inline bool report(const fs::path &path, const std::string &detail)
	{
		const auto bytes = path.u8string();
		std::lock_guard<std::mutex> lock(error_mutex);
		if(first_error.empty())
			first_error = std::string(bytes.begin(), bytes.end()) + "\n" + detail;
		return false;
	}

	inline std::string error_message()
	{
		std::lock_guard<std::mutex> lock(error_mutex);
		return first_error;
	}

	// A queue item can contain arbitrary bytes in subprocess output or text
	// supplied by the UI. Keep those bytes intact across restarts.
	inline std::string dump_item(const json &record)
	{
		try { return record.dump(); }
		catch(const json::type_error &e)
		{
			if(e.id != 316) throw;
		}

		static constexpr char digits[] = "0123456789abcdef";
		auto bytes = json::to_msgpack(record);
		std::string hex;
		hex.reserve(bytes.size() * 2);
		for(auto byte : bytes)
		{
			hex += digits[byte >> 4];
			hex += digits[byte & 15];
		}
		return json{{"msgpack_hex", std::move(hex)}}.dump();
	}

	inline json unpack_item(json record)
	{
		if(!record.contains("msgpack_hex")) return record;
		const auto &field = record.at("msgpack_hex");
		if(!field.is_string()) return {};
		const auto &hex = field.get_ref<const std::string &>();
		if(hex.size() % 2) return {};
		constexpr std::string_view digits = "0123456789abcdef";
		std::vector<std::uint8_t> bytes;
		bytes.reserve(hex.size() / 2);
		for(std::size_t i = 0; i < hex.size(); i += 2)
		{
			auto hi = digits.find(hex[i]), lo = digits.find(hex[i + 1]);
			if(hi == digits.npos || lo == digits.npos) return {};
			bytes.push_back(static_cast<std::uint8_t>(hi * 16 + lo));
		}
		return json::from_msgpack(bytes, true, false);
	}

	inline bool file_matches(const fs::path &path, std::string_view remaining)
	{
		std::ifstream file {path, std::ios::binary | std::ios::ate};
		if(!file || file.tellg() != static_cast<std::streamoff>(remaining.size())) return false;
		file.seekg(0);
		char buffer[8192];
		while(!remaining.empty())
		{
			const auto count = (std::min)(remaining.size(), sizeof buffer);
			if(!file.read(buffer, count) || remaining.substr(0, count) != std::string_view(buffer, count))
				return false;
			remaining.remove_prefix(count);
		}
		return file.peek() == std::char_traits<char>::eof() && file.eof() && !file.bad();
	}

	inline bool write_json(const fs::path &path, const json &data, int indent = -1, bool item = false)
	{
		std::string bytes;
		try { bytes = item ? dump_item(data) : data.dump(indent > 0 ? indent : -1); }
		catch(const json::exception &e) { return report(path, e.what()); }

		// Writers share the temporary filename. Compare and replace under the same lock.
		static std::mutex write_mutex;
		std::lock_guard<std::mutex> lock(write_mutex);
		if(file_matches(path, bytes)) return true;

		auto temporary = path;
		temporary += ".tmp";
		std::ofstream file {temporary, std::ios::binary | std::ios::trunc};
		if(!file) return report(temporary, "Opening temporary file, errno " + std::to_string(errno));
		file.write(bytes.data(), bytes.size());
		file.close();
		std::string failure;
		std::error_code ec;
		if(!file) failure = "Writing temporary file, errno " + std::to_string(errno);
		else
		{
			fs::rename(temporary, path, ec);
#ifdef _WIN32
			// A reader or sync client can temporarily deny delete sharing.
			for(int delay_ms : {20, 40, 80, 160, 320})
			{
				if(ec.category() != std::system_category() ||
					(ec.value() != ERROR_ACCESS_DENIED && ec.value() != ERROR_SHARING_VIOLATION &&
					 ec.value() != ERROR_LOCK_VIOLATION)) break;
				std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
				fs::rename(temporary, path, ec);
			}
#endif
			if(!ec) return true;
			failure = "Replacing file, system error " + std::to_string(ec.value());
			if(path.parent_path().filename() == "queue_history")
				failure += "\nCould not update the Undo/Redo history.";
		}
		fs::remove(temporary, ec);
		return report(path, failure);
	}

	inline json read_json(const fs::path &path)
	{
		std::ifstream file {path, std::ios::binary};
		if(!file) return {};
		try { return json::parse(file); }
		catch(const json::exception &) { return {}; }
	}

	inline std::string key(std::string_view url)
	{
		// A stable filename across versions and architectures. Readers also verify the URL.
		std::uint64_t hash {14695981039346656037ULL};
		for(unsigned char byte : url)
		{
			hash ^= byte;
			hash *= 1099511628211ULL;
		}
		std::ostringstream name;
		name << std::hex << hash;
		return name.str();
	}

	class store
	{
		fs::path directory;

		fs::path data_path(std::string_view url) const { return directory / (key(url) + ".json"); }
		fs::path done_path(std::string_view url) const { return directory / (key(url) + ".done"); }

		bool write(const fs::path &path, const json &record, bool item = false) const
		{
			std::error_code ec;
			fs::create_directories(directory, ec);
			if(ec) return report(directory, "Creating directory, system error " + std::to_string(ec.value()));
			return write_json(path, record, -1, item);
		}

	public:
		explicit store(fs::path directory) : directory {std::move(directory)} {}

		// nullopt means enumeration failed. Callers then probe each original path.
		std::optional<std::unordered_set<fs::path>> startup_files() const
		{
			std::unordered_set<fs::path> files;
			std::error_code ec;
			for(fs::directory_iterator it{directory, ec}, end; !ec && it != end; it.increment(ec))
			{
				auto name = it->path().filename().native();
#ifdef _WIN32
				for(auto &ch : name)
					if(ch >= L'A' && ch <= L'Z') ch += L'a' - L'A';
#endif
				files.emplace(std::move(name));
			}
			if(ec) return std::nullopt;
			return files;
		}

		bool has_data(const std::string &url) const
		{
			std::error_code ec;
			return fs::exists(data_path(url), ec);
		}

		json read_data(const std::string &url) const
		{
			auto record = unpack_item(read_json(data_path(url)));
			if(record.is_object() && record.contains("url") && record["url"] == url && record.contains("data"))
				return std::move(record["data"]);
			return {};
		}

		bool save_data(const std::string &url, json data) const
		{
			return write(data_path(url), {{"url", url}, {"data", std::move(data)}}, true);
		}

		fs::path removed_path() const { return directory.parent_path() / "last_removed_qitems.json"; }

		bool backup_removed(const std::string &category, const std::vector<std::string> &urls) const
		{
			json entries = json::array();
			for(const auto &url : urls)
			{
				if(is_done(url)) continue;
				json entry {{"url", url}};
				std::error_code ec;
				if(fs::exists(data_path(url), ec))
				{
					auto data = read_data(url);
					if(!data.is_object()) return report(data_path(url), "Could not read cached queue item");
					entry["data"] = std::move(data);
				}
				else if(ec) return report(data_path(url), ec.message());
				entries.push_back(std::move(entry));
			}
			if(entries.empty()) return true;
			return write_json(removed_path(), {{"category", category}, {"entries", std::move(entries)}}, -1, true);
		}

		json removed_items() const
		{
			auto snapshot = unpack_item(read_json(removed_path()));
			if(!snapshot.contains("category") || !snapshot["category"].is_string() ||
				!snapshot.contains("entries") || !snapshot["entries"].is_array()) return {};
			for(const auto &entry : snapshot["entries"])
				if(!entry.contains("url") || !entry["url"].is_string() ||
					(entry.contains("data") && !entry["data"].is_object())) return {};
			return snapshot;
		}

		bool mark_done(const std::string &url) const { return write(done_path(url), url); }
		bool is_done(const std::string &url) const { return read_json(done_path(url)) == url; }

		bool clear_done(const std::string &url) const
		{
			std::error_code ec;
			fs::remove(done_path(url), ec);
			return !ec || ec == std::errc::no_such_file_or_directory || report(done_path(url), "Removing completion record, system error " + std::to_string(ec.value()));
		}

		bool reset(const std::string &url) const
		{
			std::error_code ec;
			fs::remove(data_path(url), ec);
			if(ec && ec != std::errc::no_such_file_or_directory)
				return report(data_path(url), "Removing old data, system error " + std::to_string(ec.value()));
			return clear_done(url);
		}

		void prune(const std::unordered_set<std::string> &keep, bool protect_removed = false) const
		{
			std::unordered_set<std::string> removed_keys;
			std::error_code ec;
			for(fs::directory_iterator it {directory, ec}, end; !ec && it != end; it.increment(ec))
			{
				const auto path {it->path()};
				const auto ext {path.extension()};
				const auto record {ext == ".tmp" ? path.stem() : path.filename()};
				if((record.extension() == ".json" || record.extension() == ".done") &&
					!keep.contains(record.stem().string()))
				{
					if(protect_removed)
					{
						const auto removed = removed_items();
						if(removed.is_object())
							for(const auto &entry : removed.at("entries"))
								removed_keys.insert(key(entry.at("url").get_ref<const std::string &>()));
						else if(fs::exists(removed_path(), ec) || ec) return;
						protect_removed = false;
					}
					if(removed_keys.contains(record.stem().string())) continue;
					std::error_code remove_error;
					fs::remove(path, remove_error);
				}
			}
		}
	};
}