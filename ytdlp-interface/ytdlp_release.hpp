#pragma once
#include "json.hpp"
#include <chrono>
#include <optional>
#include <string_view>

namespace ytdlp_release
{
	// The build date in the tag can precede the GitHub publication date.
	// Nightly builds append a time or build number to the same date.
	inline std::optional<std::chrono::year_month_day> date(const nlohmann::json &release)
	{
		for(const auto field : {"tag_name", "published_at"})
		{
			const auto it = release.find(field);
			if(it == release.end() || !it->is_string()) continue;
			std::string_view s = it->get_ref<const std::string &>();
			if(s.starts_with('v')) s.remove_prefix(1);
			if(s.size() < 10 || (s[4] != '.' && s[4] != '-') || s[7] != s[4]) continue;
			auto number = [&](size_t pos, size_t count) {
				unsigned value = 0;
				for(char c : s.substr(pos, count))
				{
					if(c < '0' || c > '9') return 0u;
					value = value * 10 + (c - '0');
				}
				return value;
			};
			const auto year = number(0, 4);
			const auto day = std::chrono::year(static_cast<int>(year)) / number(5, 2) / number(8, 2);
			if(year && day.ok()) return day;
		}
		return std::nullopt;
	}
}
