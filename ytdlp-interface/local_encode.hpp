#pragma once
#include "download_progress.hpp"
#include "live_arguments.hpp"
#include <filesystem>
#include <atomic>
#include <mutex>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace local_encode
{
	namespace fs = std::filesystem;
	inline constexpr auto extensions = "*.mp4;*.mkv;*.webm;*.ts;*.m2ts;*.mts;*.mov;*.avi;*.flv;*.m4v;*.mpg;*.mpeg;*.wmv;*.vob;*.3gp;*.ogv";
	inline constexpr auto defaults = "-c:v hevc_qsv -pix_fmt p010le -profile:v main10 -preset medium -global_quality 31 -c:a copy -tag:v hvc1";

	inline bool supported(const fs::path &path)
	{
		auto ext = path.extension().u8string();
		std::string key = "*";
		for(auto c : ext)
		{
			if(c > 127) return false;
			key += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
		}
		auto list = std::string(";") + extensions + ";";
		return !ext.empty() && list.find(";" + key + ";") != std::string::npos;
	}

	// Interpret only encoding options from the user's output preset. A URL,
	// second input, arbitrary output path or overwrite switch must never get
	// through as an additional FFmpeg argument.
	inline std::vector<std::string> codec_options(const std::string &custom)
	{
		auto words = live_watch::split_options(custom);
		std::string preset;
		for(size_t i = 0; i < words.size(); ++i)
		{
			auto key = words[i].substr(0, words[i].find('='));
			if(key != "--downloader-args" && key != "--external-downloader-args") continue;
			std::string value;
			if(words[i].size() > key.size()) value = words[i].substr(key.size() + 1);
			else if(++i < words.size()) value = words[i];
			else throw std::invalid_argument("Missing downloader arguments.");
			if(!value.starts_with("ffmpeg_o:")) continue;
			if(!preset.empty()) throw std::invalid_argument("Use a single ffmpeg_o: preset for local encoding.");
			preset = value.substr(9);
			if(preset.empty()) throw std::invalid_argument("Empty ffmpeg_o: preset.");
		}
		if(preset.empty()) preset = defaults;
		auto args = live_watch::split_options(preset);
		constexpr std::string_view allowed[] = {
			"-c:v","-codec:v","-vcodec","-pix_fmt","-profile:v","-level:v","-level","-preset","-preset:v",
			"-global_quality","-global_quality:v","-tag:v","-vtag","-c:a","-codec:a","-acodec","-b:a","-ar","-ac",
			"-b:v","-maxrate","-maxrate:v","-bufsize","-bufsize:v","-minrate","-crf","-cq","-cq:v","-qp",
			"-rc","-rc:v","-quality","-quality:v","-tune","-g","-bf","-look_ahead","-look_ahead_depth",
			"-low_power","-async_depth","-rc-lookahead","-threads","-movflags","-tier","-usage","-compression_level"
		};
		bool codec = false, audio = false;
		for(size_t i = 0; i < args.size(); i += 2)
		{
			const auto &k = args[i];
			if(std::find(std::begin(allowed), std::end(allowed), k) == std::end(allowed) ||
				i+1 >= args.size() || args[i+1].empty() || args[i+1].find_first_not_of(
					"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-:") != std::string::npos)
				throw std::invalid_argument("Unsupported or incomplete local ffmpeg_o: option: " + k);
			if(k == "-c:v" || k == "-codec:v" || k == "-vcodec") codec = args[i+1] != "copy";
			if(k == "-c:a" || k == "-codec:a" || k == "-acodec") audio = true;
		}
		if(!codec) throw std::invalid_argument("Set a video encoder with -c:v in ffmpeg_o:.");
		if(!audio) args.insert(args.end(), {"-c:a", "copy"});
		return args;
	}

	inline std::string utf8(const fs::path &path)
	{
		auto s = path.u8string();
		return {s.begin(), s.end()};
	}

	inline std::vector<std::string> command(const fs::path &ffmpeg, const fs::path &source,
		const fs::path &target, const std::string &custom)
	{
		auto codec = codec_options(custom);
		std::vector<std::string> args {utf8(ffmpeg), "-hide_banner", "-nostdin", "-n", "-nostats",
			"-progress", "pipe:1", "-protocol_whitelist", "file", "-i", utf8(source),
			"-map", "0:v:0", "-map", "0:a?", "-map_metadata", "0", "-map_chapters", "0"};
		args.insert(args.end(), codec.begin(), codec.end());
		args.push_back(utf8(target));
		return args;
	}

	// Reserve a private directory on the destination volume. Publish only a
	// complete encode, using an atomic no-replace operation even across instances.
	class output
	{
		fs::path folder, stem, work;
	public:
		output() = default;
		output(const output &) = delete;
		output &operator=(const output &) = delete;
		fs::path prepare(const fs::path &source, const fs::path &dest)
		{
			std::error_code ec;
			if(!supported(source) || !fs::is_regular_file(source, ec))
				throw std::runtime_error("Video is missing or unsupported: " + utf8(source));
			folder = dest.empty() ? source.parent_path() : dest;
			stem = source.stem();
			fs::create_directories(folder, ec);
			if(ec) throw std::runtime_error("Cannot create output folder: " + utf8(folder));
			for(unsigned i = 0; i < 1000; ++i)
			{
				auto dir = folder / (".ytdlp-encode-" + std::to_string(i));
				if(fs::create_directory(dir, ec))
				{
					work = dir;
					return work / "video.mp4";
				}
				if(ec && ec != std::errc::file_exists) break;
			}
			throw std::runtime_error("Cannot reserve temporary output in " + utf8(folder));
		}

		fs::path publish(bool clean, bool ended, std::uintmax_t &bytes)
		{
			if(!clean || !ended || work.empty()) return {};
			auto temp = work / "video.mp4";
			std::error_code ec;
			if(!fs::is_regular_file(temp, ec) || !(bytes = fs::file_size(temp, ec)) || ec) return {};
			for(unsigned i = 1; i <= 10000; ++i)
			{
				auto path = folder / stem;
				path += ".encoded";
				if(i > 1) path += " (" + std::to_string(i) + ")";
				path += ".mp4";
#ifdef _WIN32
				if(MoveFileW(temp.c_str(), path.c_str())) return path;
				auto error = GetLastError();
				if(error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) break;
#else
				fs::create_hard_link(temp, path, ec);
				if(!ec) return path;
				if(ec != std::errc::file_exists) break;
#endif
			}
			throw std::runtime_error("Cannot save completed video to " + utf8(folder));
		}
		~output()
		{
			if(work.empty()) return;
			std::error_code ec;
			fs::remove(work / "video.mp4", ec);
			fs::remove(work, ec);
		}
	};

	class meter
	{
		download_progress::tracker progress;
		std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
		double total = 0, bytes = -1, seconds = -1, rate = -1;
		bool frames = false;
	public:
		bool ended = false;
		template<class Show>
		bool feed(std::string_view line, Show show)
		{
			using namespace download_progress;
			while(!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.remove_suffix(1);
			if(line.starts_with("  Duration: ") && !total)
			{
				auto text = line.substr(12);
				total = timestamp(text.substr(0, text.find(',')));
				return false;
			}
			if(line.starts_with("frame=")) frames = frames || number(field(line,"frame=")) > 0;
			else if(line.starts_with("out_time=")) seconds = timestamp(field(line, "out_time="));
			else if(line.starts_with("total_size=")) bytes = number(field(line, "total_size="));
			else if(line.starts_with("speed=")) rate = number(field(line, "speed="), "x");
			else if(line == "progress=continue" || line == "progress=end")
			{
				double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				show(progress.local_sample(total, seconds, bytes, rate, elapsed));
				ended = line == "progress=end" && frames;
			}
			else return line.starts_with("fps=") || line.starts_with("out_time_") || line.starts_with("bitrate=")
				|| line.starts_with("stream_") || line.starts_with("dup_frames=") || line.starts_with("drop_frames=");
			return true;
		}
	};

	// Pipe callbacks run on the worker. Only the UI timer touches Nana widgets.
	struct state
	{
		std::mutex mutex;
		download_progress::display latest;
		bool changed = false;
		std::string log;
		std::atomic_bool finished {false};
		bool clean = false, ended = false;
		output file;

		void append(std::string_view line)
		{
			std::lock_guard guard{mutex};
			if(log.size() > 65536) log.clear();
			log += line;
		}
		void show(const download_progress::display &d)
		{
			std::lock_guard guard{mutex};
			latest = d;
			changed = true;
		}
	};
}
