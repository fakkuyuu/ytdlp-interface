#pragma once
#include "live_history.hpp"
#include "json.hpp"
#include <algorithm>
#include <map>
#include <numeric>
#include <string>
#include <vector>

namespace queue_archive
{
	using live_watch::archive_info;
	inline constexpr unsigned column = 12;

	// The queue stores logical IDs in display order, including hidden columns.
	// Only move the new column beside Status when no r33 order has been saved.
	inline std::vector<unsigned> order(std::vector<unsigned> ids)
	{
		auto sorted = ids;
		std::sort(sorted.begin(), sorted.end());
		bool valid = sorted.size() == column || sorted.size() == column + 1;
		for(size_t i = 0; i < sorted.size(); ++i) if(sorted[i] != i) valid = false;
		if(!valid)
		{
			ids.resize(column);
			std::iota(ids.begin(), ids.end(), 0u);
		}
		if(ids.size() == column) ids.insert(std::find(ids.begin(), ids.end(), 3u) + 1, column);
		return ids;
	}

	// Never send a local path, arbitrary URL, playlist or channel to the
	// independent archive checker. Identify aliases of one video by one key.
	inline std::string key(std::string_view url)
	{
		auto id = live_watch::queue_video_id(url);
		if(!id.empty()) return id;
		if(url.starts_with("https://")) url.remove_prefix(8);
		else if(url.starts_with("http://")) url.remove_prefix(7);
		else return {};
		if(url.starts_with("www.")) url.remove_prefix(4);
		if(url.starts_with("m.")) url.remove_prefix(2);
		constexpr std::string_view prefix = "twitch.tv/videos/";
		if(!url.starts_with(prefix)) return {};
		url.remove_prefix(prefix.size());
		auto num = url.substr(0, url.find_first_of("?#"));
		if(num.ends_with('/')) num.remove_suffix(1);
		if(num.empty() || num.size() > 20 || num.find_first_not_of("0123456789") != num.npos) return {};
		return "twitch:" + std::string(num);
	}

	inline std::string metadata(const nlohmann::json &info)
	{
		if(!info.is_object() || info.contains("entries") || info.contains("local_file")) return "---";
		auto text = [&](const char *name) {
			auto i = info.find(name);
			return i != info.end() && i->is_string() ? i->get<std::string>() : std::string{};
		};
		auto flag = [&](const char *name) {
			auto i = info.find(name);
			return i != info.end() && *i == true;
		};
		archive_info result;
		auto live = text("live_status"), access = text("availability");
		if(archive_info::valid_live(live)) result.live = live;
		else if(flag("is_live")) result.live = "is_live";
		else if(flag("was_live")) result.live = "was_live";
		if(archive_info::availability(access)) result.access = access;
		return result.label();
	}

	inline std::string error(const std::string &message)
	{
		if(message.find("This live event will begin in ") != message.npos) return "Upcoming";
		return archive_info::classify("", false, "", message, false, "").label();
	}

	// Resolve only known Watch labels from saved settings and undo snapshots.
	// A transient "Checking..." is never a saved result.
	inline const archive_info *lookup(const std::string &label)
	{
		static const auto values = [] {
			std::map<std::string, archive_info> out;
			for(auto live : {"", "is_live", "is_upcoming", "was_live", "post_live", "not_live"})
				for(auto access : {"","public","unlisted","private","subscriber_only","premium_only","needs_auth",
					"removed","unavailable","failed","rate_limited","blocked","age_restricted"})
				{
					archive_info info {live,access,{}};
					out.emplace(info.label(),info);
				}
			return out;
		}();
		const auto i = values.find(label);
		return i == values.end() ? nullptr : &i->second;
	}
}
