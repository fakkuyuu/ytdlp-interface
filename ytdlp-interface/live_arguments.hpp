#pragma once
#include "json.hpp"
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace live_watch
{
	// The main combo stores an optional display label before the command line.
	// Parse only user-entered options; the channel, title and other metadata
	// never enter this string. Keep quotes/backslashes as Windows argv expects.
	inline std::vector<std::string> split_options(std::string_view input)
	{
		if(input.find('\0') != input.npos) throw std::invalid_argument("Invalid character in arguments.");
		constexpr std::string_view spaces = " \t\r\n";
		auto i = input.find_first_not_of(spaces);
		if(i != input.npos && input[i] == '[')
		{
			auto end = input.find(']', i + 1);
			if(end == input.npos) throw std::invalid_argument("Missing ] after the argument label.");
			i = input.find_first_not_of(spaces, end + 1);
		}
		std::vector<std::string> tokens;
		while(i != input.npos && i < input.size())
		{
			std::string word;
			bool quoted = false;
			while(i < input.size() && (quoted || spaces.find(input[i]) == spaces.npos))
			{
				size_t start = i;
				while(i < input.size() && input[i] == '\\') ++i;
				auto slashes = i - start;
				if(i < input.size() && input[i] == '"')
				{
					word.append(slashes / 2, '\\');
					++i;
					if(slashes % 2) word += '"';
					else if(quoted && i < input.size() && input[i] == '"') { word += '"'; ++i; }
					else quoted = !quoted;
				}
				else
				{
					word.append(slashes, '\\');
					if(i == input.size() || (!quoted && spaces.find(input[i]) != spaces.npos)) break;
					word += input[i++];
				}
			}
			if(quoted) throw std::invalid_argument("Unclosed double quote in custom arguments.");
			tokens.push_back(std::move(word));
			i = input.find_first_not_of(spaces, i);
		}
		return tokens;
	}

	struct live_arguments
	{
		bool enabled = false, skip_sleep = true;
		std::string text;
		bool operator==(const live_arguments &) const = default;

		nlohmann::json encode() const
		{
			return {{"enabled",enabled}, {"skip_sleep",skip_sleep}, {"text",text}};
		}
		static live_arguments decode(const nlohmann::json &data)
		{
			return {data.value("enabled",false), data.value("skip_sleep",true), data.value("text","")};
		}

		std::vector<std::string> options(const std::string &live_filter = "live_status=is_live") const
		{
			if(!enabled) return {};
			auto words = split_options(text);
			if(words.empty() || words.front().empty() || words.front().front() != '-')
				throw std::invalid_argument("Enter yt-dlp options or uncheck Custom arguments.");
			std::vector<std::string> out;
			for(size_t i = 0; i < words.size(); ++i)
			{
				auto &word = words[i];
				auto eq = word.find('=');
				auto key = word.substr(0, eq);
				if(word == "--") throw std::invalid_argument("Enter options only, without -- or a video URL.");
				// The scheduler owns these flags, including on fallback attempts.
				if(word == "--live-from-start" || word == "--no-live-from-start") continue;
				if(skip_sleep)
				{
					if(key == "--sleep-interval" || key == "--min-sleep-interval" ||
						key == "--max-sleep-interval" || key == "--sleep-requests" || key == "--sleep-subtitles")
					{
						if(eq == word.npos)
						{
							if(i + 1 == words.size() || words[i+1].starts_with("-"))
								throw std::invalid_argument("Missing value for a sleep option.");
							++i;
						}
						continue;
					}
					if((word == "-t" || word == "--preset-alias") && i + 1 < words.size() && words[i+1] == "sleep")
						{ ++i; continue; }
					if(word == "--preset-alias=sleep" || word == "-tsleep") continue;
				}
				if(key == "--skip-download" || key == "--no-download" || key == "--simulate" || key == "-s")
					throw std::invalid_argument("Remove simulation or skip-download options to record a live stream.");
				// Repeated match filters are ORed by yt-dlp. Restrict each branch
				// to active streams so a listing that just ended cannot start a VOD.
				if(key == "--match-filter" || key == "--match-filters")
				{
					if(eq == word.npos && i + 1 == words.size())
						throw std::invalid_argument("Missing match filter.");
					auto filter = eq == word.npos ? words[++i] : word.substr(eq+1);
					if(filter.empty() || filter == "-") throw std::invalid_argument("Enter a non-interactive match filter.");
					out.insert(out.end(), {"--match-filters", live_filter + " & " + filter});
					continue;
				}
				if(key == "--no-match-filters" || key == "--no-match-filter")
				{
					out.insert(out.end(), {"--no-match-filters", "--match-filters", live_filter});
					continue;
				}
				out.push_back(word);
			}
			return out;
		}
	};
}
