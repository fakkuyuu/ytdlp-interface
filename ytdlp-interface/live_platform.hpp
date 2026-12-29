#pragma once
#include <algorithm>
#include <string>
#include <string_view>

namespace live_platform
{
	enum class site { youtube, twitch, kick };
	inline bool slug_ok(std::string_view s)
	{
		return !s.empty() && s.size() <= 64 &&
			s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == s.npos;
	}
	// Only channel pages are accepted. Never pass arbitrary URLs to a worker.
	inline std::string channel_url(std::string_view url)
	{
		if(url.starts_with("https://")) url.remove_prefix(8);
		else if(url.starts_with("http://")) url.remove_prefix(7);
		if(url.starts_with("www.")) url.remove_prefix(4);
		const auto slash = url.find('/');
		if(slash == url.npos) return {};
		const auto host = url.substr(0, slash);
		if(host != "twitch.tv" && host != "kick.com") return {};
		auto path = url.substr(slash + 1);
		auto end = path.find_first_of("/?#");
		auto slug = path.substr(0, end);
		if(!slug_ok(slug) || slug == "video" || slug == "videos" || slug == "directory" ||
			slug == "categories" || slug == "search" || slug == "login" || slug == "clips") return {};
		if(end != path.npos && path[end] == '/')
		{
			auto suffix = path.substr(end + 1);
			suffix = suffix.substr(0, suffix.find_first_of("?#"));
			if(!suffix.empty() && suffix != "live" && suffix != "videos" && suffix != "about") return {};
		}
		std::string lower(slug);
		std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) {
			return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c;
		});
		return "https://" + std::string(host) + "/" + lower;
	}
	inline site of(std::string_view url)
	{
		if(url.starts_with("https://twitch.tv/")) return site::twitch;
		if(url.starts_with("https://kick.com/")) return site::kick;
		return site::youtube;
	}
	inline bool native_ok(std::string_view id)
	{
		return !id.empty() && id.size() <= 128 &&
			id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == id.npos;
	}
	inline std::string key(std::string_view channel, std::string_view id)
	{
		auto url = channel_url(channel);
		if(url.empty() || !native_ok(id)) return {};
		auto slash = url.find('/', 8);
		if(slash == url.npos) return {};
		return std::string(of(url) == site::twitch ? "twitch:" : "kick:") +
			url.substr(slash + 1) + ":" + std::string(id);
	}
	inline std::string key_channel(std::string_view key)
	{
		auto colon = key.find(':');
		if(colon == key.npos) return {};
		auto site_name = key.substr(0, colon);
		if(site_name != "twitch" && site_name != "kick") return {};
		auto rest = key.substr(colon + 1);
		auto split = rest.find(':');
		if(split == rest.npos || !slug_ok(rest.substr(0, split)) || !native_ok(rest.substr(split + 1))) return {};
		return channel_url(std::string("https://") + (site_name == "twitch" ? "twitch.tv/" : "kick.com/") +
			std::string(rest.substr(0, split)));
	}
	inline std::string native_id(std::string_view key)
	{
		if(key_channel(key).empty()) return std::string(key);
		return std::string(key.substr(key.rfind(':') + 1));
	}
}
