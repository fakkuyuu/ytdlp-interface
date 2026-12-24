#pragma once
#include "json.hpp"
#include <algorithm>
#include <charconv>
#include <string>

namespace fork_update
{
	inline constexpr unsigned revision = 24;
	inline unsigned revision_of(const std::string &tag)
	{
		if(!tag.starts_with('v')) return 0;
		const auto end = tag.data() + tag.size();
		const char *p = tag.data() + 1;
		unsigned n = 0;
		for(char delim : {'.', '.', '-'})
		{
			auto parsed = std::from_chars(p, end, n);
			if(parsed.ec != std::errc{} || parsed.ptr == end || *parsed.ptr != delim) return 0;
			p = parsed.ptr + 1;
		}
		if(p == end || *p != 'r') return 0;
		auto parsed = std::from_chars(p + 1, end, n);
		return parsed.ec == std::errc{} && parsed.ptr == end && n <= 65535 ? n : 0;
	}

	inline std::string url(const std::string &tag)
	{
		return "https://github.com/fakkuyuu/ytdlp-interface/releases/download/" + tag + "/ytdlp-interface.7z";
	}

	inline bool valid(const nlohmann::json &r)
	{
		if(!r.is_object() || !r.contains("tag_name") || !r["tag_name"].is_string() ||
			!r.contains("draft") || r["draft"] != false || !r.contains("prerelease") || r["prerelease"] != false ||
			!r.contains("published_at") || !r["published_at"].is_string() ||
			r["published_at"].get<std::string>().find('T') == std::string::npos ||
			!r.contains("assets") || !r["assets"].is_array() || r["assets"].size() != 1) return false;
		const auto tag = r["tag_name"].get<std::string>();
		const auto &a = r["assets"][0];
		return revision_of(tag) && a.contains("name") && a["name"] == "ytdlp-interface.7z" &&
			a.contains("browser_download_url") && a["browser_download_url"] == url(tag) &&
			a.contains("size") && a["size"].is_number_integer() && a["size"] >= 1024 && a["size"] <= 268435456;
	}

	inline nlohmann::json published(const nlohmann::json &input)
	{
		auto out = nlohmann::json::array();
		for(auto &r : input)
			if(valid(r))
			{
				out.push_back(r);
				if(!out.back()["body"].is_string()) out.back()["body"] = "";
			}
		std::sort(out.begin(), out.end(), [](const nlohmann::json &a, const nlohmann::json &b) {
			return revision_of(a["tag_name"].get<std::string>()) > revision_of(b["tag_name"].get<std::string>());
		});
		return out;
	}
}
