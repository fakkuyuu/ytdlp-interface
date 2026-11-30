#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <cerrno>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "json.hpp"

namespace queue_storage
{
	namespace fs = std::filesystem;
	using nlohmann::json;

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

	inline bool write_json(const fs::path &path, const json &data, int indent = -1)
	{
		auto temporary = path;
		temporary += ".tmp";
		std::error_code ec;
		std::ofstream file {temporary, std::ios::binary | std::ios::trunc};
		if(!file) return report(temporary, "Opening temporary file, errno " + std::to_string(errno));
		std::string failure;
		try { file << std::setw(indent > 0 ? indent : 0) << data; }
		catch(const json::exception &e) { failure = e.what(); }
		file.close();
		if(failure.empty() && !file) failure = "Writing temporary file, errno " + std::to_string(errno);
		if(failure.empty())
		{
			fs::rename(temporary, path, ec);
			if(!ec) return true;
			failure = "Replacing file, system error " + std::to_string(ec.value());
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

		bool write(const fs::path &path, const json &record) const
		{
			std::error_code ec;
			fs::create_directories(directory, ec);
			if(ec) return report(directory, "Creating directory, system error " + std::to_string(ec.value()));
			return write_json(path, record);
		}

	public:
		explicit store(fs::path directory) : directory {std::move(directory)} {}

		bool has_data(const std::string &url) const
		{
			std::error_code ec;
			return fs::exists(data_path(url), ec);
		}

		json read_data(const std::string &url) const
		{
			auto record = read_json(data_path(url));
			if(record.is_object() && record.contains("url") && record["url"] == url && record.contains("data"))
				return std::move(record["data"]);
			return {};
		}

		bool save_data(const std::string &url, json data) const
		{
			return write(data_path(url), {{"url", url}, {"data", std::move(data)}});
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

		void prune(const std::unordered_set<std::string> &keep) const
		{
			std::error_code ec;
			for(fs::directory_iterator it {directory, ec}, end; !ec && it != end; it.increment(ec))
			{
				const auto path {it->path()};
				const auto ext {path.extension()};
				const auto record {ext == ".tmp" ? path.stem() : path.filename()};
				if((record.extension() == ".json" || record.extension() == ".done") &&
					!keep.contains(record.stem().string()))
				{
					std::error_code remove_error;
					fs::remove(path, remove_error);
				}
			}
		}
	};
}
