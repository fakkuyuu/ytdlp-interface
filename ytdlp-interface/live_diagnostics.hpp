#pragma once
#include "json.hpp"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace live_watch
{
	// Decode only for display. Never rewrite the stored URL, the scheduler's
	// key or a link that will be passed to the browser or yt-dlp.
	inline std::string display_handle(const std::string &raw)
	{
		if(!raw.starts_with("@") || raw.find('%') == raw.npos) return raw;
		std::string decoded;
		for(size_t i = 0; i < raw.size(); ++i)
		{
			if(raw[i] != '%') { decoded += raw[i]; continue; }
			if(raw.size() - i < 3) return raw;
			unsigned value = 0;
			auto start = raw.data() + i + 1;
			auto parsed = std::from_chars(start, start + 2, value, 16);
			if(parsed.ec != std::errc{} || parsed.ptr != start + 2) return raw;
			if(value < 128 && !((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
				(value >= '0' && value <= '9') || value == '-' || value == '_' || value == '.')) return raw;
			decoded += static_cast<char>(value);
			i += 2;
		}
		// Reject malformed UTF-8 and invisible direction overrides.
		if(decoded.find("\xe2\x80") != decoded.npos || decoded.find("\xe2\x81") != decoded.npos) return raw;
		try { (void)nlohmann::json(decoded).dump(); }
		catch(const nlohmann::json::exception &) { return raw; }
		return decoded;
	}

	inline bool missing_streams_tab(std::string_view error)
	{
		return error.find("This channel does not have a streams tab") != error.npos;
	}

	struct recording_trace
	{
		std::optional<uint32_t> exit_code;
		std::vector<std::string> errors;
		std::string warning;
		bool ended = false, skipped = false;

		// Keep short diagnostics, never command lines, full stderr, cookies,
		// signed URLs or paths. Preserve recognized causes even on redacted lines.
		static std::string message(std::string_view text)
		{
			auto lower = std::string(text.substr(0, 2048));
			for(char &c : lower) if(c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
			auto has = [&](std::string_view part) { return lower.find(part) != lower.npos; };
			if(has("did not get any data blocks")) return "Did not get any data blocks";
			if(has("video is no longer live")) return "Video is no longer live";
			if(has("downloaded file is empty")) return "The downloaded file is empty";
			if(has("http error "))
			{
				const auto pos = lower.find("http error ") + 11;
				auto digits = lower.substr(pos, 3);
				if(digits.size() == 3 && digits.find_first_not_of("0123456789") == digits.npos)
					return "HTTP Error " + digits;
			}
			if(has("no space left") || has("not enough space")) return "Insufficient disk space";
			if(has("permission denied") || has("access is denied")) return "Access denied";
			if(has("invalid data found when processing input")) return "Invalid data found when processing input";
			if(has("timed out")) return "Timed out";
			if(has("connection reset")) return "Connection reset";
			if(has("unable to download video data")) return "Unable to download video data";
			if(has("requested format is not available")) return "Requested format is not available";
			if(has("postprocessing:") && has("ffmpeg")) return "FFmpeg postprocessing error";
			if(has("cookie")) return "Cookie error (details hidden)";
			if(has("authorization") || has("token") || has("secret") || has("header") ||
				has("proxy") || has("password") || has("bearer") || has("api key") || has("api_key") ||
				has("credential") || has("signature") || has("session") || has("://") ||
				text.find_first_of("/\\@?&=\"'%") != text.npos)
				return "Details hidden (may contain private data)";
			if(text.empty() || text.size() > 240 || std::any_of(text.begin(), text.end(),
				[](unsigned char c) { return c < 32 || c == 127; })) return "Unrecognized diagnostic";
			try { (void)nlohmann::json(std::string(text)).dump(); }
			catch(const nlohmann::json::exception &) { return "Unrecognized diagnostic"; }
			return std::string(text);
		}

		void observe(std::string_view line, bool opened, bool saved)
		{
			bool error = line.starts_with("ERROR:");
			const bool warn = line.starts_with("WARNING:");
			if(!error && !warn && !line.starts_with("[download]")) return;
			if(line.find("Video is no longer live") != line.npos) ended = true;
			if(line.find("Skipping fragment") != line.npos || line.find("Skipping unavailable fragment") != line.npos ||
				line.find("fragment not found") != line.npos) skipped = true;
			if(!error && !warn) return;
			line.remove_prefix(error ? 6 : 8);
			while(!line.empty() && line.front() == ' ') line.remove_prefix(1);
			auto msg = message(line);
			if(!error)
			{
				if(msg != "Video is no longer live") warning = std::move(msg);
				return;
			}
			msg = std::string(saved ? "After save" : opened ? "During recording" : "Before recording") +
				" - ERROR: " + msg;
			if(std::find(errors.begin(), errors.end(), msg) != errors.end()) return;
			if(errors.size() == 3) errors.pop_back();
			errors.push_back(std::move(msg));
		}

		std::string describe(bool from_start, bool marker, bool nonempty, const std::string &fallback) const
		{
			std::string text = from_start ? "From start" : "From live edge";
			text += "   |   yt-dlp exit: " + (exit_code ? std::to_string(*exit_code) : "unknown");
			text += marker ? (nonempty ? "   |   File found" : "   |   File unverified") : "   |   No save confirmation";
			for(const auto &line : errors) text += "\r\n" + line;
			if(errors.empty() && fallback.starts_with("ERROR:")) text += "\r\nERROR: " + message(fallback.substr(6));
			else if(errors.empty() && !exit_code && !fallback.empty())
			{
				// Worker-generated errors can be arbitrary strings. Save only known labels.
				if(fallback == "Worker failed" || fallback == "Recording startup timed out" ||
					fallback == "Cannot start child job" || fallback == "Select yt-dlp.exe in Settings")
					text += "\r\n" + fallback;
				else text += "\r\nRecording worker failed before returning an exit code.";
			}
			else if(errors.empty() && exit_code && *exit_code != 0) text += "\r\nNo ERROR line received.";
			if(ended) text += "\r\nEnd notice: Video is no longer live";
			if(skipped) text += "\r\nWarning: skipped media fragment";
			if(!warning.empty()) text += "\r\nLast warning: " + warning;
			return text;
		}
	};
}
