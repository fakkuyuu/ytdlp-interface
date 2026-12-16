#pragma once

#include "json.hpp"
#include <string>
#include <string_view>

namespace youtube_ad
{
	enum class result { plain, found, missing, invalid, ambiguous };
	inline const char *message(result r)
	{
		switch(r)
		{
			case result::invalid: return "Invalid YouTube ad data. Copy debug info again during the ad.";
			case result::ambiguous: return "Multiple ad IDs found. Copy debug info again during the ad.";
			default: return "No ad ID found. Copy debug info while the YouTube ad is playing.";
		}
	}

	inline bool id_key(std::string_view key)
	{
		return key == "addocid" || key == "ad_docid" ||
		       key == "addebug_videoId" || key == "ad_debug_videoId";
	}

	// Never forward a debug dump to the URL/line parser, even when it is malformed.
	// Only recognize ad-specific fields on the top-level player object.
	inline result prepare(std::wstring &text)
	{
		const auto start = text.find_first_not_of(L" \r\n\t\ufeff");
		if(start == text.npos) return result::plain;
		const auto input = std::wstring_view(text).substr(start);
		if(input.front() != L'{')
		{
			// A truncated dump or one mixed with a URL list must not leak its embedded URLs.
			if(input.find(L"\"addocid\"") == input.npos && input.find(L"\"ad_docid\"") == input.npos &&
				input.find(L"\"addebug_videoId\"") == input.npos && input.find(L"\"ad_debug_videoId\"") == input.npos &&
				input.find(L"\"docid\"") == input.npos)
				return result::plain;
			text.clear();
			return result::invalid;
		}

		using json = nlohmann::json;
		std::string id;
		result state = result::missing;
		try
		{
			if(input.size() > 1024 * 1024) throw result::invalid;
			// Use parse events so contradictory repeated keys cannot silently replace one another.
			bool ad_field = false;
			auto observe = [&](int depth, json::parse_event_t event, json &value)
			{
				using event_t = json::parse_event_t;
				if(depth > 48) throw result::invalid;
				if(depth != 1) return true;
				if(event == event_t::key)
					ad_field = id_key(value.get_ref<const std::string &>());
				else if(ad_field)
				{
					ad_field = false;
					if(event != event_t::value || !value.is_string()) throw result::invalid;
					const auto &candidate = value.get_ref<const std::string &>();
					// YouTube can report "empty_video", which also passes the 11-character test.
					if(candidate.empty() || candidate == "empty_video") return true;
					if(candidate.size() != 11 || candidate.find_first_not_of(
						"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != candidate.npos)
						throw result::invalid;
					if(!id.empty() && id != candidate) throw result::ambiguous;
					id = candidate;
				}
				return true;
			};
			const auto parsed = json::parse(input.begin(), input.end(), observe, false);
			if(!parsed.is_object()) state = result::invalid;
			else if(!id.empty()) state = result::found;
		}
		catch(result error) { state = error; }
		catch(const json::exception &) { state = result::invalid; }

		text.clear();
		if(state == result::found)
		{
			text = L"https://www.youtube.com/watch?v=";
			text.append(id.begin(), id.end());
		}
		return state;
	}
}
