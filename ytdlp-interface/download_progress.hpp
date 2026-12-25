#pragma once

#include "json.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace download_progress
{
	// Use the formats and range actually selected for this invocation. Keep
	// stderr enabled for FFmpeg statistics, without changing any codec options.
	inline constexpr wchar_t arguments[] =
		L"--print \"before_dl:YI31:M%(.{duration,section_start,section_end,live_status,is_live,format_id,filesize,filesize_approx})j"
		L"\t%(requested_formats.:.{format_id,filesize,filesize_approx})j\" "
		L"--progress-template \"download:YI31:D%(progress.{status,downloaded_bytes,total_bytes,total_bytes_estimate,speed,eta,elapsed})j"
		L"\t%(info.format_id)s\" --progress --no-quiet --newline --print \"after_move:YI31:A%(id)s\" ";

	struct display
	{
		unsigned value = 0; // tenths of a percent
		std::string status = "downloading", eta = " ", caption;
	};

	inline std::string decimal(double value, int precision)
	{
		std::ostringstream out;
		out.imbue(std::locale::classic());
		out << std::fixed << std::setprecision(precision) << value;
		return out.str();
	}

	inline std::string size_text(double bytes)
	{
		if(!(bytes >= 0) || !std::isfinite(bytes)) return "--";
		constexpr const char *units[] = {" B", " KiB", " MiB", " GiB", " TiB"};
		unsigned n = 0;
		while(n < 4 && bytes >= 1024) { bytes /= 1024; ++n; }
		return decimal(bytes, n == 0 ? 0 : (bytes >= 100 ? 1 : 2)) + units[n];
	}

	inline std::string clock_text(long long seconds)
	{
		std::ostringstream out;
		out.imbue(std::locale::classic());
		out << std::setfill('0') << std::setw(2) << seconds / 3600 << ':'
			<< std::setw(2) << seconds / 60 % 60 << ':' << std::setw(2) << seconds % 60;
		return out.str();
	}

	inline std::string finish_time(std::time_t now, long long seconds)
	{
		auto local = [](std::time_t t, std::tm &result) {
#ifdef _WIN32
			return localtime_s(&result, &t) == 0;
#else
			return localtime_r(&t, &result) != nullptr;
#endif
		};
		std::tm start {}, finish {};
		if(!local(now, start) || !local(now + seconds, finish)) return "--";
		char buf[32] {};
		const bool same_day = start.tm_year == finish.tm_year && start.tm_yday == finish.tm_yday;
		std::strftime(buf, sizeof(buf), same_day ? "%H:%M:%S" : "%m/%d %H:%M:%S", &finish);
		return buf;
	}

	// FFmpeg writes space-padded fields, including negative/unknown initial
	// timestamps and, on fast encodes, scientific notation for speed.
	inline std::string_view field(std::string_view line, std::string_view key)
	{
		auto pos = line.find(key);
		if(pos == line.npos) return {};
		line.remove_prefix(pos + key.size());
		auto first = line.find_first_not_of(" \t");
		if(first == line.npos) return {};
		line.remove_prefix(first);
		return line.substr(0, line.find_first_of(" \t"));
	}

	inline double number(std::string_view s, std::string_view suffix = {})
	{
		if(s.size() <= suffix.size() || !s.ends_with(suffix)) return -1;
		s.remove_suffix(suffix.size());
		double value = 0;
		auto end = s.data() + s.size();
		auto r = std::from_chars(s.data(), end, value);
		return r.ec == std::errc{} && r.ptr == end && std::isfinite(value) && value >= 0 ? value : -1;
	}

	inline double timestamp(std::string_view s)
	{
		auto a = s.find(':'), b = s.rfind(':');
		if(a == b || s.starts_with('-')) return -1;
		double h = number(s.substr(0, a)), m = number(s.substr(a + 1, b - a - 1)), sec = number(s.substr(b + 1));
		if(h < 0 || h > 1e6 || m < 0 || m >= 60 || sec < 0 || sec >= 60) return -1;
		return h * 3600 + m * 60 + sec;
	}

	inline double ff_bytes(std::string_view s)
	{
		double scale = 1;
		for(auto suffix : {"B", "KiB", "MiB", "GiB", "TiB"})
		{
			double n = number(s, suffix);
			if(n >= 0) return n * scale;
			scale *= 1024;
		}
		return number(s, "kB") * 1024;
	}

	class tracker
	{
		using json = nlohmann::json;
		using clock = std::chrono::steady_clock;
		struct part
		{
			std::string id;
			double total = 0, bytes = 0;
			bool done = false;
		};
		std::vector<part> parts;
		std::string format;
		double duration = 0, fallback;
		bool live = false, active = false, processing = false, failed = false;
		bool waiting_for_finish = false, saw_finish = false, existing = false, external = false;
		size_t moved = 0, selected = 0;
		unsigned high = 0;
		clock::time_point start;
		display view;

		static double get(const json &obj, const char *key)
		{
			auto i = obj.find(key);
			if(i == obj.end() || !i->is_number()) return 0;
			double n = i->get<double>();
			return std::isfinite(n) && n > 0 ? n : 0;
		}

		static std::string id(const json &obj)
		{
			auto i = obj.find("format_id");
			return i != obj.end() && i->is_string() ? i->get<std::string>() : "";
		}

		void add(const json &obj)
		{
			double total = get(obj, "filesize");
			parts.push_back({id(obj), total ? total : get(obj, "filesize_approx")});
		}

		void begin(const json &meta, const json &streams, clock::time_point now)
		{
			if(active || !meta.is_object()) { failed = true; return; }
			active = true;
			processing = waiting_for_finish = saw_finish = existing = external = false;
			start = now;
			high = 0;
			view = {};
			format = id(meta);
			live = meta.contains("is_live") && meta["is_live"] == true;
			live = live || (meta.contains("live_status") && meta["live_status"] == "is_live");
			double from = get(meta, "section_start"), end = get(meta, "section_end");
			if(!end && !live)
			{
				end = get(meta, "duration");
				if(!end) end = fallback;
			}
			// time= is relative to the beginning of the output, even after -ss.
			duration = end > from ? end - from : 0;
			parts.clear();
			if(streams.is_array())
				for(const auto &item : streams)
					if(item.is_object()) add(item);
			if(parts.empty()) add(meta);
			selected = parts.size();
		}

		void report(double fraction, double bytes, double estimate, double left, const std::string &rate,
			double elapsed, std::time_t wall)
		{
			view = {};
			if(fraction < 0 || !std::isfinite(fraction))
			{
				view.caption = "Elapsed " + clock_text(static_cast<long long>(elapsed)) + "  |  " + size_text(bytes);
				return;
			}
			// Neither a final muxer timestamp nor 100% of one stream is success.
			high = (std::max)(high, static_cast<unsigned>((std::min)(999., fraction * 1000)));
			view.value = high;
			view.status = decimal(high / 10., 1) + "%";
			view.caption = view.status + "  |  " + rate;
			if(left >= 0 && left < 31536000)
			{
				auto seconds = static_cast<long long>(std::ceil(left));
				view.eta = clock_text(seconds);
				view.caption += "  |  ETA " + view.eta + "  |  Finish " + finish_time(wall, seconds);
			}
			view.caption += "  |  " + size_text(bytes) + " / " + (estimate > 0 ? "~" + size_text(estimate) : "--");
		}

		void postprocess(double bytes)
		{
			processing = true;
			view = {high, "processing", " ", "Processing"};
			if(bytes > 0) view.caption += "  |  " + size_text(bytes);
		}

		double saved() const
		{
			double result = 0;
			for(const auto &p : parts) result += p.bytes;
			return result;
		}

		void ffmpeg(std::string_view line, double elapsed, std::time_t wall)
		{
			waiting_for_finish = external = true;
			sample(timestamp(field(line, "time=")), ff_bytes(field(line, "size=")),
				number(field(line, "speed="), "x"), elapsed, wall);
		}

		void sample(double time, double bytes, double speed, double elapsed, std::time_t wall)
		{
			if(time < 0 && high) return; // missing or negative PTS on a later update
			if(speed <= 0 && elapsed > .25 && time > 0) speed = time / elapsed;
			double fraction = duration > 0 && time >= 0 ? (std::min)(1., time / duration) : -1;
			double left = fraction >= 0 && speed > 0 ? (std::max)(0., duration - time) / speed : -1;
			// MP4 can report just a 44-byte header until the first flush.
			double estimate = fraction > 0 && bytes >= 1024 ? bytes / fraction : 0;
			// An external downloader can handle a combined A/V stream in one
			// process, or process separate .f<ID>. destinations in sequence.
			if(selected < parts.size() && parts.size() > 1)
			{
				double prior = saved();
				if(bytes >= 0) bytes += prior;
				if(fraction >= 0) fraction = (static_cast<double>(selected) + fraction) / static_cast<double>(parts.size());
				if(selected + 1 < parts.size()) { estimate = 0; left = -1; }
				else if(estimate > 0) estimate += prior;
			}
			report(fraction, bytes, estimate, left, speed > 0 ? decimal(speed, 2) + "x" : "--", elapsed, wall);
		}

		bool native(const json &data, std::string_view key, double elapsed, std::time_t wall)
		{
			if(!data.is_object() || !data.contains("status")) return false;
			auto &status = data["status"];
			bool done = status == "finished";
			if(!done && status != "downloading") return false;
			auto it = std::find_if(parts.begin(), parts.end(), [&](const part &p) { return p.id == key; });
			if(it == parts.end())
			{
				if(key != format && !format.empty()) return false;
				// One FFmpeg invocation wrote the combined stream.
				parts.assign(1, part{format});
				it = parts.begin();
			}
			if(it->done) return false;
			double total = get(data, "total_bytes");
			if(!total) total = get(data, "total_bytes_estimate");
			if(total) it->total = total;
			it->bytes = get(data, "downloaded_bytes");
			if(done)
			{
				// yt-dlp's external FD emits 'finished' only on a zero
				// downloader return code. Never infer that from Lsize=.
				saw_finish = it->done = true;
				waiting_for_finish = false;
				if(!it->bytes) it->bytes = it->total;
				it->total = it->bytes;
				if(std::all_of(parts.begin(), parts.end(), [](const part &p) { return p.done; }))
				{
					postprocess(saved());
					return true;
				}
				// A separate FFmpeg audio pass still has its full timeline
				// ahead. Do not switch to a byte ratio at the pass boundary.
				if(external) return false;
			}
			else waiting_for_finish = true;

			double sum = 0;
			for(const auto &p : parts)
			{
				if(!p.total) { sum = 0; break; }
				sum += (std::max)(p.total, p.bytes);
			}
			double bytes = saved(), rate = get(data, "speed");
			double fraction = !live && sum > 0 ? bytes / sum : -1;
			double left = rate > 0 ? (sum - bytes) / rate : -1;
			if(left < 0 && parts.size() == 1 && get(data, "eta")) left = get(data, "eta");
			report(fraction, bytes, sum, left, rate > 0 ? size_text(rate) + "/s" : "--", elapsed, wall);
			return true;
		}

	public:
		explicit tracker(double duration_hint = 0) : fallback(duration_hint) {}

		// Direct FFmpeg output has no yt-dlp hooks. Share the display math
		// without synthesizing download events or treating a timestamp as success.
		display local_sample(double total, double time, double bytes, double speed, double elapsed)
		{
			duration = total;
			sample(time, bytes, speed, elapsed, std::time(nullptr));
			return view;
		}

		// Called after the worker has waited for yt-dlp and checked nonempty,
		// distinct after_move files. Multiple ranges have separate receipts.
		bool verified(bool clean_exit, size_t outputs, size_t expected = 1) const
		{
			return clean_exit && !failed && !active && moved >= expected && moved == outputs && outputs > 0;
		}

		template<class Render>
		bool feed(std::string_view line, Render render, clock::time_point now = clock::now(), std::time_t wall = std::time(nullptr))
		{
			while(!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
			auto split = line.find('\t');
			if(line.starts_with("ERROR:")) failed = true;
			if(line.starts_with("YI31:M"))
			{
				if(split == line.npos) { failed = true; return true; }
				begin(json::parse(line.substr(6, split - 6), nullptr, false),
					json::parse(line.substr(split + 1), nullptr, false), now);
				if(active) render(view);
				return true;
			}
			if(line.starts_with("YI31:A"))
			{
				if(!active || waiting_for_finish || (!saw_finish && !existing) ||
					(saw_finish && !std::all_of(parts.begin(), parts.end(), [](const part &p) { return p.done; })))
					failed = true;
				++moved;
				active = false;
				return true;
			}
			double elapsed = active ? std::chrono::duration<double>(now - start).count() : 0;
			if(line.starts_with("YI31:D"))
			{
				if(active && !processing && split != line.npos &&
					native(json::parse(line.substr(6, split - 6), nullptr, false), line.substr(split + 1), elapsed, wall))
					render(view);
				return true;
			}
			if(!active || processing) return false;
			if(line.starts_with("[download]") && line.find("has already been downloaded") != line.npos)
				existing = true;
			if(line.starts_with("[download] Destination:"))
			{
				selected = parts.size();
				for(size_t i = 0; i < parts.size(); ++i)
					if(line.find(".f" + parts[i].id + ".") != line.npos) selected = i;
			}
			if(line.starts_with("[Merger]") || line.starts_with("[Fixup") || line.starts_with("[ExtractAudio]"))
			{
				postprocess(saved());
				render(view);
				return false;
			}
			if((line.starts_with("frame=") || line.starts_with("size=") || line.starts_with("Lsize=")) &&
				line.find("time=") != line.npos && line.find("size=") != line.npos)
			{
				ffmpeg(line, elapsed, wall);
				render(view);
				return true;
			}
			return false;
		}
	};
}
