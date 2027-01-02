#pragma once
#include "queue_channel.hpp"
#include "live_arguments.hpp"
#include "live_history.hpp"
#include <atomic>
#include <chrono>
#include <charconv>
#include <filesystem>
#include <future>
#include <functional>
#include <list>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <cstdint>
#include <sstream>

namespace live_watch
{
	using json = nlohmann::json;
	using clock_type = std::chrono::steady_clock;
	using seconds = std::chrono::seconds;
	using instant = clock_type::time_point;

	inline std::string normalize(std::string input)
	{
		auto first = input.find_first_not_of(" \r\n\t");
		if(first == input.npos || input.size() > 2048) return {};
		input = input.substr(first, input.find_last_not_of(" \r\n\t") - first + 1);
		if(input.starts_with("@")) input = "https://www.youtube.com/" + input;
		else if(input.starts_with("UC") && input.size() == 24) input = "https://www.youtube.com/channel/" + input;
		else if(input.starts_with("www.youtube.com/") || input.starts_with("youtube.com/")) input = "https://" + input;
		return queue_channel::web_link(input, true);
	}

	inline int interval_value(std::string_view s)
	{
		int value = 0;
		const auto end = s.data() + s.size();
		auto parsed = std::from_chars(s.data(), end, value);
		return parsed.ec == std::errc{} && parsed.ptr == end && value >= 15 && value <= 86400 ? value : 0;
	}

	struct channel
	{
		std::string url;
		bool enabled = true;
		bool operator==(const channel &) const = default;
	};

	struct settings
	{
		std::vector<channel> channels;
		std::string folder;
		int interval = 60;
		bool from_start = true, scan_cookies = false;
		live_arguments custom;

		bool add(const std::string &input)
		{
			auto url = normalize(input);
			if(url.empty() || std::any_of(channels.begin(), channels.end(),
				[&](const auto &c) { return c.url == url; })) return false;
			channels.push_back({url});
			return true;
		}
		bool enabled(const std::string &url) const
		{
			return std::any_of(channels.begin(), channels.end(), [&](const auto &c){ return c.enabled && c.url == url; });
		}
		json encode() const
		{
			json a = json::array();
			for(auto &c : channels) a.push_back({{"url", c.url}, {"enabled", c.enabled}});
			return {{"channels", a}, {"interval", interval}, {"folder", folder},
				{"from_start", from_start}, {"scan_cookies", scan_cookies}, {"custom", custom.encode()}};
		}
		static settings decode(const json &data)
		{
			settings cfg;
			cfg.interval = data.at("interval").get<int>();
			cfg.from_start = data.at("from_start").get<bool>();
			cfg.scan_cookies = data.value("scan_cookies", false);
			if(data.contains("custom")) cfg.custom = live_arguments::decode(data.at("custom"));
			cfg.folder = data.at("folder").get<std::string>();
			if(!interval_value(std::to_string(cfg.interval)) || !data.at("channels").is_array() ||
				cfg.folder.empty() || cfg.folder.find('\0') != std::string::npos) throw std::invalid_argument("Live settings");
			for(const auto &c : data.at("channels"))
			{
				if(!cfg.add(c.at("url").get<std::string>())) throw std::invalid_argument("Live channel");
				cfg.channels.back().enabled = c.at("enabled").get<bool>();
			}
			return cfg;
		}
	};

	struct stream { std::string id, title; };
	struct result
	{
		bool ok = false, saved = false, partial_file = false;
		uintmax_t file_bytes = 0;
		std::string error, channel_name, file, recorded_title;
		std::vector<stream> live;
		unsigned entries = 0;
		std::string archive_line;
		bool processing = false;
		recording_trace trace;

		// Check the final media file on the worker, never on the GUI timer.
		// after_move by itself cannot tell us that the target is still there.
		void inspect_file(bool salvage_partial = false, bool cleanup_fragments = false)
		{
			file_bytes = 0;
			partial_file = false;
			if(file.empty()) return;
			try
			{
				std::error_code ec;
				const auto final_path = std::filesystem::path(std::u8string(file.begin(), file.end()));
				bool aggregate_ready = false;
				bool empty_final = false;
				const bool final_is_regular = std::filesystem::is_regular_file(final_path, ec);
				// A missing final file is expected when recovering "<file>.part" after STOP.
				// Some Windows filesystem implementations report it through ec rather
				// than only returning false; do not abort the recovery path for that case.
				if(ec == std::errc::no_such_file_or_directory || ec == std::errc::not_a_directory)
					ec.clear();
				else if(ec) return;
				if(final_is_regular)
				{
					const auto size = std::filesystem::file_size(final_path, ec);
					if(ec) return;
					if(size)
					{
						file_bytes = size;
						aggregate_ready = true;
					}
					else empty_final = true;
				}
				if(!aggregate_ready)
				{
					if(!salvage_partial) return;
					ec.clear();
					auto partial_path = final_path;
					partial_path += ".part";
					if(!std::filesystem::is_regular_file(partial_path, ec) || ec) return;
					const auto size = std::filesystem::file_size(partial_path, ec);
					if(ec || !size) return;

					// Preserve processed JSONL records before cleaning raw fragments.
					// This also handles a STOP that arrives before yt-dlp's final rename.
					if(empty_final)
					{
						ec.clear();
						std::filesystem::remove(final_path, ec);
						if(ec) return;
					}
					ec.clear();
					std::filesystem::rename(partial_path, final_path, ec);
					if(ec)
					{
						partial_file = true;
						file_bytes = size;
						const auto encoded = partial_path.u8string();
						file.assign(reinterpret_cast<const char *>(encoded.data()), encoded.size());
						return; // Keep every raw fragment when the aggregate cannot be preserved.
					}
					partial_file = true;
					file_bytes = size;
					aggregate_ready = true;
				}
				if(!aggregate_ready) return;

				if(cleanup_fragments)
				{
					// Delete raw fragments only after a clean, complete chat download.
					// STOP-recovered aggregates keep their raw fragments for data recovery.
					auto directory = final_path.parent_path();
					if(directory.empty()) directory = ".";
					auto prefix = final_path.filename().u8string();
					prefix += u8".part-Frag";
					std::error_code scan_error;
					for(std::filesystem::directory_iterator it(directory, scan_error), end;
						!scan_error && it != end; it.increment(scan_error))
					{
						const auto name = it->path().filename().u8string();
						if(name.starts_with(prefix))
						{
							std::error_code remove_error;
							std::filesystem::remove(it->path(), remove_error);
						}
					}
					auto resume_index = final_path;
					resume_index += ".ytdl";
					std::error_code remove_error;
					std::filesystem::remove(resume_index, remove_error);
				}
			}
			catch(const std::exception &) {}
		}

		void parse_output(const std::string &line)
		{
			auto destination = [&](std::string_view prefix) {
				if(!line.starts_with(prefix)) return false;
				auto value = std::string_view(line).substr(prefix.size());
				while(!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
				while(!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r')) value.remove_suffix(1);
				if(value.size() >= 2 && value.front() == '"' && value.back() == '"')
				{
					value.remove_prefix(1);
					value.remove_suffix(1);
				}
				if(value.empty() || value.find('\0') != value.npos) return false;
				file.assign(value);
				return true;
			};
			if(destination("[download] Destination: ") || destination("[info] Writing video subtitles to: ")) return;
			// JSON quoting keeps Windows slashes, spaces and embedded newlines intact.
			auto read = [&](std::string_view prefix, std::string &dest) {
				if(!line.starts_with(prefix)) return;
				auto field = json::parse(line.substr(prefix.size()), nullptr, false);
				if(!field.is_string()) return;
				auto value = field.get<std::string>();
				if(!value.empty() && value != "NA" && value.find('\0') == value.npos) dest = std::move(value);
			};
			read("LW_FILE:", file);
			read("LW_CHANNEL:", channel_name);
			read("LW_TITLE:", recorded_title);
		}

		void parse_entry(const std::string &line)
		{
			auto entry = json::parse(line, nullptr, false);
			if(!entry.is_object()) return;
			auto field = [&](const char *key) {
				auto it = entry.find(key);
				return it != entry.end() && it->is_string() ? it->get<std::string>() : std::string{};
			};
			const auto id = field("id");
			if(!valid_id(id)) return;
			++entries;
			if(channel_name.empty()) channel_name = field("channel");
			if(channel_name.empty()) channel_name = field("uploader");
			auto state = field("live_status");
			if(state == "is_live" || (state.empty() && entry.contains("is_live") && entry.at("is_live") == true))
				live.push_back({id, field("title")});
		}
	};

	// All arguments are separate until CreateProcessW. No shell, URL aliases or
	// implicit inheritance from the queue. Probes never receive live options.
	struct tools
	{
		std::string exe, ffmpeg, proxy, browser, cookies;
		bool quickjs = false;
	};
	inline std::string archive_url(const std::string &id)
	{
		if(valid_id(id)) return video_url(id);
		if(!id.starts_with("twitch:")) return {};
		const auto num = id.substr(7);
		if(num.empty() || num.size() > 20 || num.find_first_not_of("0123456789") != num.npos) return {};
		return "https://www.twitch.tv/videos/" + num;
	}

	inline std::string default_watch_output_template()
	{
		return "%(channel,uploader|Channel).48s [%(channel_id,uploader_id,id)s]/%(title).120B [%(id)s] %(epoch)s.%(ext)s";
	}

	// Reuse only the output filename template from recording Custom arguments.
	inline std::string output_template_from_args(std::string_view text, std::string fallback)
	{
		try
		{
			auto args = split_options(text);
			for(size_t i = 0; i < args.size(); ++i)
			{
				if(args[i] == "-o" || args[i] == "--output")
				{
					if(i + 1 < args.size() && !args[i + 1].empty()) fallback = args[++i];
				}
				else if(args[i].starts_with("--output=") && args[i].size() > 9) fallback = args[i].substr(9);
				else if(args[i].starts_with("-o") && args[i].size() > 2) fallback = args[i].substr(2);
			}
		}
		catch(const std::exception &) {}
		return fallback;
	}

	struct request
	{
		std::string url;
		stream video;
		bool from_start = false;
		// A fallback belongs to the same recording, even if the user has
		// selected a different profile since the first attempt.
		std::optional<live_arguments> profile = std::nullopt;
		// Keep stderr only in memory. It can contain private URLs and paths.
		std::string first_error;
		// Like a channel scan, an archive query is a short, cancellable
		// metadata job, but it targets one exact video and never records.
		std::string archive_id;
		std::string first_report;
		bool direct_live = false; // Second probe of the same channel, never a recording.
		bool chat_job = false;
		std::string chat_folder, chat_output;
		bool chat() const { return chat_job; }
		bool archive() const { return !archive_id.empty(); }
		bool scan() const { return video.id.empty(); }
		std::vector<std::string> args(const tools &bin, const settings &cfg) const
		{
			std::vector<std::string> a {bin.exe, "--ignore-config",
				"--socket-timeout", "12", "--extractor-retries", "1"};
			if(scan()) a.push_back("--no-warnings");
			if(direct_live && (!scan() || archive())) throw std::invalid_argument("Invalid live probe");
			if(archive() && (!scan() || archive_url(archive_id).empty())) throw std::invalid_argument("Archive video ID");
			if(chat_job)
			{
				if(!valid_id(video.id)) throw std::invalid_argument("Live chat video ID");
				if(!bin.proxy.empty()) a.insert(a.end(), {"--proxy", bin.proxy});
				if(!bin.browser.empty()) a.insert(a.end(), {"--cookies-from-browser", bin.browser});
				else if(!bin.cookies.empty()) a.insert(a.end(), {"--cookies", bin.cookies});
				if(bin.quickjs) a.insert(a.end(), {"--js-runtimes", "quickjs"});
				a.insert(a.end(), {"--encoding", "utf-8", "--no-playlist", "--skip-download",
					"--write-subs", "--sub-langs", "live_chat", "--no-overwrites"});
				if(!chat_folder.empty()) a.insert(a.end(), {"--paths", chat_folder});
				a.insert(a.end(), {"--output", chat_output.empty() ? default_watch_output_template() : chat_output,
					"--", video_url(video.id)});
				return a;
			}
			auto extra = scan() ? std::vector<std::string>{} : (profile ? *profile : cfg.custom).options();
			auto specified = [&](std::string_view key) {
				return std::any_of(extra.begin(), extra.end(), [key](const auto &arg) {
					return arg == key || (arg.starts_with(key) && arg.size() > key.size() && arg[key.size()] == '=');
				});
			};
			if(!bin.proxy.empty() && !specified("--proxy")) a.insert(a.end(), {"--proxy", bin.proxy});
			if((!scan() || cfg.scan_cookies) && !specified("--cookies") && !specified("--cookies-from-browser") &&
				!specified("--no-cookies") && !specified("--no-cookies-from-browser"))
			{
				if(!bin.browser.empty()) a.insert(a.end(), {"--cookies-from-browser", bin.browser});
				else if(!bin.cookies.empty()) a.insert(a.end(), {"--cookies", bin.cookies});
			}
			if(archive())
			{
				if(bin.quickjs) a.insert(a.end(), {"--js-runtimes", "quickjs"});
				a.insert(a.end(), {"--encoding", "utf-8", "--no-playlist", "--simulate", "--skip-download",
					"--print", "LW_ARCHIVE:%(id)s|%(live_status)s|%(availability)s", "--", archive_url(archive_id)});
				return a;
			}
			if(direct_live)
			{
				// /live may redirect to a watch URL. Resolve the video and request
				// only the fields needed by parse_entry, never the full manifest.
				if(bin.quickjs) a.insert(a.end(), {"--js-runtimes", "quickjs"});
				a.insert(a.end(), {"--encoding", "utf-8", "--no-playlist", "--playlist-end", "1",
					"--no-wait-for-video", "--simulate", "--skip-download", "--ignore-no-formats-error",
					"--print", "%(.{id,title,channel,uploader,live_status,is_live})j", "--", url + "/live"});
				return a;
			}
			if(scan())
			{
				a.insert(a.end(), {"--encoding", "utf-8", "--flat-playlist", "--playlist-end", "15", "--dump-json", "--", url + "/streams"});
				return a;
			}
			if(bin.quickjs && !specified("--js-runtimes")) a.insert(a.end(), {"--js-runtimes", "quickjs"});
			if(!bin.ffmpeg.empty() && !specified("--ffmpeg-location")) a.insert(a.end(), {"--ffmpeg-location", bin.ffmpeg});
			// Put user options after the live defaults so -f, -o, -P, merge
			// format, retries, etc. take precedence. Keep the control protocol last.
			a.insert(a.end(), {"--retries", "5", "--fragment-retries", "5", "--hls-use-mpegts",
				"--merge-output-format", "mkv", "--windows-filenames",
				"--paths", cfg.folder, "--output",
				default_watch_output_template()});
			if(!specified("--match-filters")) a.insert(a.end(), {"--match-filters", "live_status=is_live"});
			a.insert(a.end(), extra.begin(), extra.end());
			a.insert(a.end(), {"--no-playlist", "--no-simulate", "--no-overwrites",
				from_start ? "--live-from-start" : "--no-live-from-start",
				"--encoding", "utf-8", "--newline", "--progress",
				"--progress-template", "download:LW_BYTES:%(progress.downloaded_bytes)s",
				"--print", "before_dl:LW_OPEN:%(id)s", "--print", "before_dl:LW_CHANNEL:%(channel)j",
				"--print", "before_dl:LW_TITLE:%(title)j", "--print", "after_move:LW_FILE:%(filepath)j",
				"--print", "after_move:LW_SAVED:%(id)s",
				"--", video_url(video.id)});
			return a;
		}
	};

	struct control
	{
		std::atomic_bool stop {false}, opened {false};
		std::atomic_uint64_t bytes {0};
	};
	using token = std::shared_ptr<control>;
	using launch_fn = std::function<std::future<result>(const request &, token)>;

	// One chat worker per video ID, shared by the main queue and Live Watch.
	class chat_manager
	{
	public:
		struct completion { std::string id, url; result output; };
	private:
		struct task { std::string id, url; token state; std::future<result> done; };
		std::vector<task> jobs;
	public:
		bool active(const std::string &id) const
		{
			return std::any_of(jobs.begin(), jobs.end(), [&](const auto &job) { return job.id == id; });
		}
		bool start(request req, const launch_fn &launch)
		{
			if(!req.chat() || !valid_id(req.video.id) || active(req.video.id)) return false;
			auto state = std::make_shared<control>();
			try
			{
				auto done = launch(req, state);
				if(!done.valid()) return false;
				jobs.push_back({req.video.id, req.url, std::move(state), std::move(done)});
				return true;
			}
			catch(const std::exception &) { return false; }
		}
		void stop(const std::string &id)
		{
			for(auto &job : jobs) if(job.id == id) job.state->stop = true;
		}
		void stop_all() { for(auto &job : jobs) job.state->stop = true; }
		std::vector<completion> tick()
		{
			std::vector<completion> finished;
			for(auto it = jobs.begin(); it != jobs.end();)
			{
				if(it->done.wait_for(seconds(0)) != std::future_status::ready) { ++it; continue; }
				result output;
				try { output = it->done.get(); }
				catch(const std::exception &e) { output.error = e.what(); }
				catch(...) { output.error = "Unknown live chat worker failure"; }
				finished.push_back({it->id, it->url, std::move(output)});
				it = jobs.erase(it);
			}
			return finished;
		}
		void shutdown()
		{
			stop_all();
			for(auto &job : jobs) if(job.done.valid()) job.done.wait();
			jobs.clear();
		}
		~chat_manager() { shutdown(); }
	};
	struct status
	{
		instant due {};
		std::string name, checked, detail;
		std::string last_id, last_result;
		bool error = false;
		bool no_tab = false;
		std::string check_detail;
	};
	struct job
	{
		request req;
		token state;
		std::future<result> done;
	};

	// Run only on an explicit request. Keep one check in flight, independent
	// from the recording jobs and their duplicate guard. The window may close.
	class archive_checks
	{
		std::deque<std::string> pending;
		std::optional<job> current;
		instant next {};
		size_t total = 0, completed = 0;
		std::string message;

		static recording *find(recording_history &log, const std::string &id)
		{
			for(auto &entry : log.items) if(entry.id == id && !entry.active()) return &entry;
			return nullptr;
		}

	public:
		size_t revision = 0;
		bool active() const { return current.has_value() || !pending.empty(); }
		bool stopping() const { return current && current->state->stop; }
		std::string current_id() const { return current ? current->req.archive_id : ""; }
		bool checking(const std::string &id) const { return current && current->req.archive_id == id; }
		std::string progress() const
		{
			if(stopping()) return "Stopping...";
			if(!total) return message;
			return (active() ? "Checking " : message) + std::to_string(completed) + "/" + std::to_string(total);
		}
		void begin(const recording_history &log, const std::vector<std::string> &ids)
		{
			if(active() || log.unreadable) return;
			std::unordered_set<std::string> wanted(ids.begin(), ids.end());
			for(auto it = log.items.rbegin(); it != log.items.rend(); ++it)
				if(!it->active() && valid_id(it->id) && wanted.erase(it->id)) pending.push_back(it->id);
			reset_count();
		}
		void begin_queue(const std::vector<std::string> &ids)
		{
			if(active()) return;
			std::unordered_set<std::string> seen;
			for(const auto &id : ids)
				if(!archive_url(id).empty() && seen.insert(id).second) pending.push_back(id);
			reset_count();
		}
	private:
		void reset_count()
		{
			total = pending.size();
			completed = 0;
			message = total ? "Checked " : "No finished recordings selected";
			next = {};
			++revision;
		}
	public:
		void stop()
		{
			pending.clear();
			if(current) current->state->stop = true;
			message = "Stopped ";
			++revision;
		}
		void shutdown()
		{
			stop();
			current.reset();
		}
		void tick(instant now, recording_history &log, const launch_fn &launch, const std::string &stamp)
		{
			advance(now, launch, stamp, [&](const auto &id) { return find(log, id) != nullptr; },
				[&](const auto &id, archive_info info) {
					if(auto row = find(log, id))
					{
						row->archive = std::move(info);
						log.changed();
					}
				});
		}
		template<class Eligible, class Apply>
		void advance(instant now, const launch_fn &launch, const std::string &stamp, Eligible eligible, Apply apply)
		{
			if(current)
			{
				if(current->done.wait_for(seconds(0)) != std::future_status::ready) return;
				auto finished = std::move(*current);
				current.reset();
				++revision;
				if(finished.state->stop) return;
				result out;
				try { out = finished.done.get(); }
				catch(...) { out.error = "Worker failed"; }
				++completed;
				auto &id = finished.req.archive_id;
				const auto marker_id = id.starts_with("twitch:") ? "v" + id.substr(7) : id;
				auto info = archive_info::classify(marker_id, out.ok, out.archive_line, out.error, out.processing, stamp);
				if(info.access == "rate_limited")
				{
					message = "Rate limited. Stopped at ";
					pending.clear();
				}
				apply(id, std::move(info));
				next = now + seconds(2);
			}
			if(now < next) return;
			while(!pending.empty())
			{
				request req;
				req.archive_id = std::move(pending.front());
				pending.pop_front();
				++revision;
				if(!eligible(req.archive_id)) { --total; continue; }
				auto state = std::make_shared<control>();
				try
				{
					auto f = launch(req, state);
					if(!f.valid()) throw std::runtime_error("Archive check failed");
					current.emplace(job{std::move(req), std::move(state), std::move(f)});
				}
				catch(...)
				{
					pending.clear();
					message = "Could not start. Checked ";
				}
				break;
			}
		}
	};

	// Only the GUI thread owns scheduler state. Workers get an immutable snapshot
	// of one command and communicate via the future and the three atomics above.
	using chat_start_fn = std::function<void(const stream &, const std::string &, const live_arguments &)>;

	class monitor
	{
		std::list<job> jobs;
		std::vector<std::string> saved;
		std::unordered_set<std::string> current_only;
		void start(request req, const launch_fn &launch)
		{
			auto state = std::make_shared<control>();
			auto f = launch(req, state);
			jobs.push_back({std::move(req), std::move(state), std::move(f)});
		}
	public:
		settings cfg;
		recording_history log;
		archive_checks archives;
		std::map<std::string, status> rows;
		bool dirty = false;
		void restore_saved(const json &ids)
		{
			if(ids.is_array()) for(auto &id : ids)
				if(id.is_string() && valid_id(id.get<std::string>())) saved.push_back(id.get<std::string>());
		}
		json history() const { return saved; }
		bool seen(const std::string &id) const
		{
			return std::find(saved.begin(), saved.end(), id) != saved.end() ||
				std::any_of(jobs.begin(), jobs.end(), [&](auto &j){ return j.req.video.id == id; });
		}
		size_t recordings(const std::string &url = {}) const
		{
			return std::count_if(jobs.begin(), jobs.end(), [&](auto &j) {
				return !j.req.scan() && (url.empty() || url == j.req.url);
			});
		}
		bool scanning(const std::string &url, bool direct_only = false) const
		{
			return std::any_of(jobs.begin(), jobs.end(), [&](const auto &j){
				return j.req.scan() && j.req.url == url && (!direct_only || j.req.direct_live);
			});
		}
		std::string video_link(const std::string &url) const
		{
			// Match the first recording shown in activity(), including a retry.
			for(auto &j : jobs) if(!j.req.scan() && j.req.url == url)
				return video_url(j.req.video.id);
			if(auto row = rows.find(url); row != rows.end() && !row->second.last_id.empty())
				return video_url(row->second.last_id);
			if(auto r = log.latest(url)) return r->url();
			return {};
		}
		std::vector<std::string> recording_ids(const std::string &url) const
		{
			std::vector<std::string> ids;
			for(const auto &job : jobs)
				if(!job.req.scan() && job.req.url == url && std::find(ids.begin(), ids.end(), job.req.video.id) == ids.end())
					ids.push_back(job.req.video.id);
			return ids;
		}
		std::string activity(const std::string &url) const
		{
			for(auto &j : jobs) if(!j.req.scan() && j.req.url == url)
			{
				if(j.state->stop) return "Stopping...";
				auto n = recordings(url);
				std::string mode = j.state->opened ? "REC " : "Starting ";
				mode += j.req.from_start ? "from start" : "from now";
				if(!j.req.first_error.empty()) mode += " (retry)";
				if(n > 1) mode += " x" + std::to_string(n);
				if(auto bytes = j.state->bytes.load()) mode += "  " + std::to_string(bytes / 1048576) + " MiB";
				return mode + "  " + j.req.video.title;
			}
			return {};
		}
		void apply(settings next)
		{
			for(auto &j : jobs) if(!next.enabled(j.req.url)) j.state->stop = true;
			for(auto &c : next.channels)
				if(!cfg.enabled(c.url) || cfg.interval != next.interval) rows[c.url].due = {};
			std::erase_if(rows, [&](auto &r) { return !next.enabled(r.first); });
			cfg = std::move(next);
		}
		void shutdown()
		{
			archives.shutdown();
			for(auto &j : jobs)
			{
				j.state->stop = true;
				if(!j.req.scan()) log.finish(j.req.video.id, "Stopped");
			}
			jobs.clear(); // async tasks release their private process trees before returning
		}
		~monitor() { shutdown(); }

		void tick(instant now, const std::string &stamp, const launch_fn &launch, const std::string &date_time = {}, const chat_start_fn &start_chat = {})
		{
			for(auto it = jobs.begin(); it != jobs.end();)
			{
				if(it->done.wait_for(seconds(0)) != std::future_status::ready) { ++it; continue; }
				auto j = std::move(*it);
				it = jobs.erase(it);
				auto &r = j.req;
				if(j.state->stop || !cfg.enabled(r.url))
				{
					if(!r.scan()) log.finish(r.video.id, "Stopped");
					continue;
				}
				result out;
				try { out = j.done.get(); }
				catch(...) { out.error = "Worker failed"; }
				auto &row = rows[r.url];
				const bool retry = !r.first_error.empty();
				auto report = [&] {
					return out.trace.describe(r.from_start, out.saved, out.file_bytes != 0, out.error);
				};
				auto finish = [&](std::string state, std::string note, std::string error = {}) {
					auto diagnostic = report();
					if(!r.first_report.empty()) diagnostic = r.first_report + "\r\n\r\nRetry: " + diagnostic;
					log.finish(r.video.id, state, out.file, out.channel_name, out.recorded_title, note, diagnostic);
					row.last_id = r.video.id;
					row.last_result = state + "  " + stamp + "  " + note;
					if(retry) row.last_result += "  From start: " + r.first_error;
					if(!error.empty()) row.last_result += "  " + error;
					row.last_result += "  " + r.video.title;
					row.detail = row.last_result;
				};
				if(r.scan())
				{
					row.checked = stamp;
					if(!out.channel_name.empty()) row.name = out.channel_name;
					// Replace the completed /streams job in its existing scan slot.
					// Keep the same URL key, cancellation rules and next poll deadline.
					row.no_tab = r.direct_live || (!out.ok && missing_streams_tab(out.error));
					row.error = false;
					if(!r.direct_live && row.no_tab)
					{
						row.check_detail = "No streams tab. Checking /live...";
						request probe {r.url};
						probe.direct_live = true;
						start(std::move(probe), launch);
						continue;
					}
					if(r.direct_live)
					{
						// Never start a tight retry loop after a slow two-step poll.
						if(row.due <= now) row.due = now + seconds(cfg.interval);
						if(!out.ok && out.error.find("The channel is not currently live") != std::string::npos)
						{
							row.check_detail = "No streams tab. /live: not live.";
							continue;
						}
						if(!out.ok || !out.entries)
						{
							row.error = true;
							row.check_detail = "Check failed: /live: " +
								(out.ok ? std::string("No video information returned") : out.error);
							continue;
						}
						row.check_detail = out.live.empty() ? "No streams tab. /live: not live." :
							"No streams tab. Live stream found via /live.";
					}
					else
					{
						row.error = !out.ok;
						row.check_detail = row.error ? "Check failed: " + out.error :
							out.entries ? "" : "No streams listed";
						if(row.error) continue;
					}
					for(auto &v : out.live)
					{
						if(seen(v.id)) continue;
						start({r.url, v, cfg.from_start && !current_only.contains(v.id), cfg.custom}, launch);
						log.begin({v.id, date_time.empty() ? stamp : date_time,
							display_handle(row.name.empty() ? r.url.substr(r.url.find(".com/") + 5) : row.name),
							v.title, "Recording", cfg.folder, {}, r.url, {}});
						if(start_chat) start_chat(v, cfg.folder, cfg.custom);
						// activity() supplies the current title while recording.
					}
				}
				else if(out.saved && (out.ok || out.file_bytes))
				{
					std::string note = retry ? "From start failed. Retried from now. " : "";
					if(out.file_bytes)
					{
						note += out.file_bytes < 1048576 ? std::to_string(out.file_bytes) + " bytes" :
							std::to_string(out.file_bytes / 1048576) + " MiB";
						finish(!out.ok ? "File + error" : retry ? "Saved (retry)" : "Saved", note, out.error);
					}
					else finish("Unverified", note + "yt-dlp reported a save but the file was missing, empty or unreadable.");
					// Preserve the existing duplicate guard for yt-dlp's save marker.
					saved.push_back(r.video.id);
					if(saved.size() > 512) saved.erase(saved.begin());
					current_only.erase(r.video.id);
					dirty = true;
				}
				else if(r.from_start && !out.ok)
				{
					current_only.insert(r.video.id);
					request fallback {r.url, r.video, false, r.profile, out.error.empty() ? "Recording failed" : out.error};
					fallback.first_report = report();
					start(std::move(fallback), launch);
					row.detail = "Retrying from now: " + out.error;
				}
				else
				{
					std::string note = retry ? "From start failed. " : "";
					if(!out.ok)
						finish("Failed", note + (retry ? "Retry failed. " : "") + "Check for partial files.", out.error);
					else if(retry || j.state->opened)
						finish("Unverified", note + (retry ? "Retry ended without a confirmed save." :
							"No save confirmation. Check for partial files."));
					else
						finish("Not started", "Skipped before download. Stream may have ended or been filtered.");
					// Never loop on a stale URL: resume only after another live result.
				}
			}

			archives.tick(now, log, launch, date_time);
			auto checks = std::count_if(jobs.begin(), jobs.end(), [](auto &j){ return j.req.scan(); });
			while(checks < 2)
			{
				const channel *next = nullptr;
				for(auto &c : cfg.channels)
					if(c.enabled && !scanning(c.url) && rows[c.url].due <= now &&
						(!next || rows[c.url].due < rows[next->url].due)) next = &c;
				if(!next) break;
				rows[next->url].due = now + seconds(cfg.interval);
				start({next->url, {}, false}, launch);
				++checks;
			}
		}
	};
}
