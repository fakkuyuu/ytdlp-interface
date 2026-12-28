#pragma once
#include "json.hpp"
#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace queue_channel
{
	enum class tab { none, other, media };

	inline tab youtube_tab(std::wstring_view url)
	{
		auto path = url.substr(0, url.find_first_of(L"?#"));
		while(path.ends_with(L'/')) path.remove_suffix(1);
		auto slash = path.rfind(L'/');
		if(slash == path.npos) return tab::none;
		const auto name = path.substr(slash + 1);
		if(name == L"videos" || name == L"shorts" || name == L"streams" ||
			name == L"podcasts" || name == L"releases") return tab::media;
		if(name == L"featured" || name == L"playlists" || name == L"community") return tab::other;
		return tab::none;
	}

	// Treat metadata (including old queue files) as untrusted browser input.
	inline std::string web_link(std::string_view link, bool youtube)
	{
		const auto start = link.starts_with("https://") ? 8u : link.starts_with("http://") ? 7u : 0u;
		if(!start || std::any_of(link.begin(), link.end(), [](unsigned char c) {
			return c <= 32 || c == 127 || c == '"' || c == '\\';
		})) return {};
		auto rest = link.substr(start);
		auto end = rest.find_first_of("/?#");
		const auto host = rest.substr(0, end);
		if(host.empty() || host.find('@') != host.npos) return {};
		if(host != "www.youtube.com" && host != "youtube.com" &&
			host != "m.youtube.com" && host != "music.youtube.com")
			return youtube ? std::string{} : std::string(link);

		if(end == rest.npos || rest[end] != '/') return {};
		auto path = rest.substr(end + 1);
		// Drop tabs, tracking queries and fragments, preserving non-ASCII handles.
		size_t prefix = 0;
		if(path.starts_with("@")) prefix = 1;
		else if(path.starts_with("channel/")) prefix = 8;
		else if(path.starts_with("user/")) prefix = 5;
		else if(path.starts_with("c/")) prefix = 2;
		else return {};
		path = path.substr(0, path.find_first_of("/?#", prefix));
		if(path.size() <= prefix || path.substr(prefix) == "." || path.substr(prefix) == "..") return {};
		return "https://www.youtube.com/" + std::string(path);
	}

	inline std::string resolve(const nlohmann::json &info, bool youtube, std::string_view source)
	{
		auto field = [&](const char *name) -> std::string_view {
			auto it = info.find(name);
			if(it == info.end() || !it->is_string()) return {};
			return it->get_ref<const std::string &>();
		};
		// A stable ID also merges videos whose URLs use different channel handles.
		const auto id = field("channel_id");
		if(youtube && id.size() == 24 && id.starts_with("UC") &&
			id.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") == id.npos)
			return "https://www.youtube.com/channel/" + std::string(id);
		for(const auto key : {"channel_url", "uploader_url"})
		{
			auto link = web_link(field(key), youtube);
			if(!link.empty()) return link;
		}
		if(!youtube) return {};
		const auto handle = field("uploader_id");
		if(handle.starts_with("@") && handle.find_first_of("/?#") == handle.npos)
		{
			auto link = web_link("https://www.youtube.com/" + std::string(handle), true);
			if(!link.empty()) return link;
		}
		// A queued channel page can be opened before its metadata arrives.
		return web_link(source, true);
	}

	struct selection
	{
		std::vector<std::string> links;
		std::unordered_set<std::string> seen;
		size_t missing {0};

		void add(std::string link)
		{
			if(link.empty()) ++missing;
			else if(seen.insert(link).second) links.push_back(std::move(link));
		}
	};
}
