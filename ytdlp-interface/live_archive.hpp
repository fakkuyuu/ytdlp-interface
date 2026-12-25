#pragma once

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

namespace live_watch
{
	// Only store short, known states. yt-dlp errors can contain private paths,
	// proxy credentials, browser names or URLs and must not enter the history.
	enum class archive_tone { neutral, ready, waiting, active, members, hidden, removed, unknown };

	struct archive_info
	{
		std::string live, access, checked;

		static bool valid_live(std::string_view s)
		{
			return s == "was_live" || s == "post_live" || s == "is_live" ||
				s == "is_upcoming" || s == "not_live";
		}

		static bool availability(std::string_view s)
		{
			return s == "public" || s == "unlisted" || s == "private" ||
				s == "subscriber_only" || s == "premium_only" || s == "needs_auth";
		}

		static bool valid_access(std::string_view s)
		{
			return availability(s) || s == "removed" || s == "unavailable" ||
				s == "failed" || s == "rate_limited" || s == "blocked" || s == "age_restricted";
		}

		std::string label() const
		{
			if(access == "subscriber_only") return "Members only";
			if(access == "premium_only") return "Premium only";
			if(access == "private") return "Private";
			if(access == "removed") return "Removed";
			if(access == "needs_auth") return "Login required";
			if(access == "age_restricted") return "Age restricted";
			if(access == "unavailable") return "Unavailable";
			if(access == "failed") return "Check failed";
			if(access == "rate_limited") return "Rate limited";
			if(access == "blocked") return "Blocked";
			if(live == "post_live") return "post_live";
			if(live == "is_live") return "Live";
			if(live == "is_upcoming") return "Upcoming";
			if(live == "was_live") return access == "unlisted" ? "was_live (unlisted)" : "was_live";
			if(access == "unlisted") return "Unlisted";
			if(live == "not_live") return "Video";
			if(access == "public") return "Public";
			return "Unchecked";
		}

		archive_tone tone() const
		{
			if(access == "subscriber_only" || access == "premium_only") return archive_tone::members;
			if(access == "private") return archive_tone::hidden;
			if(access == "removed") return archive_tone::removed;
			if(!access.empty() && access != "public" && access != "unlisted") return archive_tone::unknown;
			if(live == "is_live") return archive_tone::active;
			if(live == "post_live" || live == "is_upcoming") return archive_tone::waiting;
			if(live == "was_live" || live == "not_live" || !access.empty()) return archive_tone::ready;
			return archive_tone::neutral;
		}

		// Only a matching marker from a successful single-video extraction
		// establishes availability. A generic "unavailable" is not a deletion.
		static archive_info classify(const std::string &id, bool ok, const std::string &marker,
			std::string error, bool processing, const std::string &stamp)
		{
			archive_info result {{}, {}, stamp};
			const auto prefix = "LW_ARCHIVE:" + id + "|";
			if(ok && marker.starts_with(prefix))
			{
				const auto sep = marker.find('|', prefix.size());
				if(sep != marker.npos)
				{
					auto state = marker.substr(prefix.size(), sep - prefix.size());
					auto access = marker.substr(sep + 1);
					if(valid_live(state)) result.live = state;
					if(availability(access)) result.access = access;
					if(!result.live.empty() || !result.access.empty()) return result;
				}
			}
			for(char &c : error) if(c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
			// Match Japanese errors as UTF-8 even on non-UTF-8 MSVC builds.
			auto has = [&](std::initializer_list<std::string_view> patterns) {
				for(auto s : patterns) if(error.find(s) != error.npos) return true;
				return false;
			};
			if(has({"subscriber-only content", "subscribers only", "members-only", "members only", "members of this channel", "members of the channel", "channel's members", "channel members",
				"join this channel", "available to members", "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x90\xe3\x83\xbc\xe9\x99\x90\xe5\xae\x9a", "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x90\xe3\x83\xbc\xe3\x81\xae\xe3\x81\xbf",
				"\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x90\xe3\x83\xbc\xe3\x81\xa7\xe3\x81\x82\xe3\x82\x8b\xe5\xbf\x85\xe8\xa6\x81", "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x90\xe3\x83\xbc\xe3\x81\xab\xe3\x81\xaa\xe3\x82\x8b", "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x90\xe3\x83\xbc\xe3\x81\xab\xe3\x81\xae\xe3\x81\xbf", "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x90\xe3\x83\xbc\xe3\x82\xb7\xe3\x83\x83\xe3\x83\x97\xe3\x81\xab\xe7\x99\xbb\xe9\x8c\xb2"}))
				result.access = "subscriber_only";
			else if(has({"private video", "video is private", "video has been made private",
				"\xe9\x9d\x9e\xe5\x85\xac\xe9\x96\x8b\xe5\x8b\x95\xe7\x94\xbb", "\xe3\x81\x93\xe3\x81\xae\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe9\x9d\x9e\xe5\x85\xac\xe9\x96\x8b", "\xe9\x9d\x9e\xe5\x85\xac\xe9\x96\x8b\xe3\x81\xae\xe5\x8b\x95\xe7\x94\xbb"})) result.access = "private";
			else if(has({"video has been removed", "video was removed", "video has been deleted", "video was deleted", "video has been taken down",
				"removed by the uploader", "removed by the user", "deleted by the uploader", "deleted by the user",
				"\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe5\x89\x8a\xe9\x99\xa4\xe3\x81\x95\xe3\x82\x8c", "\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\x8c\xe5\x89\x8a\xe9\x99\xa4\xe3\x81\x95\xe3\x82\x8c", "\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe6\x8a\x95\xe7\xa8\xbf\xe8\x80\x85\xe3\x81\xab\xe3\x82\x88\xe3\x81\xa3\xe3\x81\xa6\xe5\x89\x8a\xe9\x99\xa4", "\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe3\x83\xa6\xe3\x83\xbc\xe3\x82\xb6\xe3\x83\xbc\xe3\x81\xab\xe3\x82\x88\xe3\x82\x8a\xe5\x89\x8a\xe9\x99\xa4", "\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe3\x83\xa6\xe3\x83\xbc\xe3\x82\xb6\xe3\x83\xbc\xe3\x81\xab\xe3\x82\x88\xe3\x81\xa3\xe3\x81\xa6\xe5\x89\x8a\xe9\x99\xa4",
				"\xe5\x8b\x95\xe7\x94\xbb\xe3\x82\x92\xe5\x89\x8a\xe9\x99\xa4\xe3\x81\x97\xe3\x81\xbe\xe3\x81\x97\xe3\x81\x9f", "\xe3\x82\xa2\xe3\x83\x83\xe3\x83\x97\xe3\x83\xad\xe3\x83\xbc\xe3\x83\x89\xe3\x81\x97\xe3\x81\x9f\xe3\x83\xa6\xe3\x83\xbc\xe3\x82\xb6\xe3\x83\xbc\xe3\x81\x8c\xe5\x89\x8a\xe9\x99\xa4"})) result.access = "removed";
			else if(has({"http error 429", "too many requests", "rate-limited", "rate limit",
				"not a bot", "\xe3\x83\xad\xe3\x83\x9c\xe3\x83\x83\xe3\x83\x88\xe3\x81\xa7\xe3\x81\xaf\xe3\x81\xaa\xe3\x81\x84", "\xe3\x83\xaa\xe3\x82\xaf\xe3\x82\xa8\xe3\x82\xb9\xe3\x83\x88\xe3\x81\x8c\xe5\xa4\x9a\xe3\x81\x99\xe3\x81\x8e"})) result.access = "rate_limited";
			else if(has({"youtube premium", "premium only"})) result.access = "premium_only";
			else if(has({"age-restricted", "confirm your age", "\xe5\xb9\xb4\xe9\xbd\xa2\xe5\x88\xb6\xe9\x99\x90", "\xe5\xb9\xb4\xe9\xbd\xa2\xe7\xa2\xba\xe8\xaa\x8d"})) result.access = "age_restricted";
			else if(has({"sign in", "log in", "login required", "\xe3\x83\xad\xe3\x82\xb0\xe3\x82\xa4\xe3\x83\xb3\xe3\x81\x97\xe3\x81\xa6"})) result.access = "needs_auth";
			else if(has({"not available in your country", "blocked it", "blocked in", "\xe3\x83\x96\xe3\x83\xad\xe3\x83\x83\xe3\x82\xaf\xe3\x81\x95\xe3\x82\x8c", "\xe3\x81\x8a\xe4\xbd\x8f\xe3\x81\xbe\xe3\x81\x84\xe3\x81\xae\xe5\x9b\xbd"}))
				result.access = "blocked";
			else if(processing || has({"live_status=post_live", "being processed by youtube", "\xe5\x87\xa6\xe7\x90\x86\xe3\x81\x97\xe3\x81\xa6\xe3\x81\x84\xe3\x81\xbe\xe3\x81\x99"}))
				result.live = "post_live";
			else if(has({"video unavailable", "video is unavailable", "video is no longer available",
				"video is not available", "recording is not available", "recording is unavailable",
				"\xe3\x81\x93\xe3\x81\xae\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe5\x86\x8d\xe7\x94\x9f\xe3\x81\xa7\xe3\x81\x8d\xe3\x81\xbe\xe3\x81\x9b\xe3\x82\x93", "\xe3\x81\x93\xe3\x81\xae\xe5\x8b\x95\xe7\x94\xbb\xe3\x81\xaf\xe5\x88\xa9\xe7\x94\xa8\xe3\x81\xa7\xe3\x81\x8d\xe3\x81\xbe\xe3\x81\x9b\xe3\x82\x93"}))
				result.access = "unavailable";
			else result.access = "failed";
			return result;
		}
	};
}
