#pragma once
#include "queue_channel.hpp"
#include "live_platform.hpp"
#include "live_archive.hpp"
#include "live_diagnostics.hpp"
#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace live_watch
{
	inline bool valid_id(std::string_view id)
	{
		return id.size() == 11 && id.find_first_not_of(
			"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == id.npos;
	}

	inline bool valid_stream_id(std::string_view id)
	{
		return valid_id(id) || !live_platform::key_channel(id).empty();
	}
	inline std::string video_url(const std::string &id)
	{
		return valid_id(id) ? "https://www.youtube.com/watch?v=" + id : live_platform::key_channel(id);
	}

	// Existing queue rows can also have a timestamp or a shortened YouTube URL.
	// Never substitute a playlist URL for an individual archive.
	inline std::string queue_video_id(std::string_view url)
	{
		if(url.starts_with("https://")) url.remove_prefix(8);
		else if(url.starts_with("http://")) url.remove_prefix(7);
		if(url.starts_with("www.")) url.remove_prefix(4);
		if(url.starts_with("m.")) url.remove_prefix(2);
		if(url.find("?list=") != url.npos || url.find("&list=") != url.npos) return {};
		for(auto prefix : {std::string_view("youtube.com/watch?v="), std::string_view("youtu.be/"),
				std::string_view("youtube.com/live/"), std::string_view("youtube.com/shorts/")})
		{
			if(!url.starts_with(prefix)) continue;
			auto tail = url.substr(prefix.size());
			auto id = tail.substr(0, tail.find_first_of("?#&/"));
			if(valid_id(id)) return std::string(id);
		}
		return {};
	}

	struct recording
	{
		std::string id, started, channel, title, status, folder, file;
		std::string channel_url, note;
		archive_info archive;
		std::string diagnostic;
		std::string report() const
		{
			std::string text = "Recording result: " + status;
			if(!started.empty()) text += "   |   Started: " + started;
			if(!note.empty()) text += "\r\n" + note;
			text += "\r\n\r\n";
			if(!diagnostic.empty()) return text + diagnostic;
			if(active()) return text + "Recording in progress.";
			return text + "No exit details saved for this recording.";
		}
		bool active() const { return status == "Recording"; }
		std::string url() const { return video_url(id); }
	};

	// Separate from the small live-saved.json duplicate guard. Removing a
	// display row must not trigger a second recording or touch a media file.
	struct recording_history
	{
		std::vector<recording> items; // oldest first
		size_t revision = 0;
		bool dirty = false, unreadable = false;

		void changed() { ++revision; dirty = true; }

		void begin(recording entry)
		{
			if(!valid_stream_id(entry.id)) return;
			// One visible entry per broadcast, even after a retry or interruption.
			std::erase_if(items, [&](const auto &old) { return old.id == entry.id; });
			items.push_back(std::move(entry));
			changed();
		}

		const recording *latest(const std::string &link) const
		{
			if(!link.empty()) for(auto it = items.rbegin(); it != items.rend(); ++it)
				if(it->channel_url == link) return &*it;
			return nullptr;
		}

		void finish(const std::string &id, const std::string &state, const std::string &file = {},
			const std::string &channel = {}, const std::string &title = {}, const std::string &note = {},
			const std::string &diagnostic = {})
		{
			for(auto it = items.rbegin(); it != items.rend(); ++it)
				if(it->id == id && it->active())
				{
					it->status = state;
					it->note = note;
					it->diagnostic = diagnostic;
					it->file = file;
					if(!channel.empty()) it->channel = channel;
					if(!title.empty()) it->title = title;
					changed();
					return;
				}
		}

		void remove(const std::unordered_set<std::string> &ids)
		{
			if(std::erase_if(items, [&](const auto &r) { return !r.active() && ids.contains(r.id); })) changed();
		}

		void import_ids(const nlohmann::json &ids)
		{
			if(!ids.is_array()) return;
			std::unordered_set<std::string> known;
			for(const auto &value : ids)
			{
				if(!value.is_string()) continue;
				const auto &id = value.get_ref<const std::string &>();
				if(valid_stream_id(id) && known.insert(id).second)
					items.push_back({id, {}, {}, {}, "Saved (ID)", {}, {}});
			}
			if(!items.empty()) changed();
		}

		nlohmann::json encode() const
		{
			auto data = nlohmann::json::array();
			for(const auto &r : items)
			{
				data.push_back({{"id",r.id}, {"started",r.started}, {"channel",r.channel}, {"title",r.title},
					{"status",r.status}, {"folder",r.folder}, {"file",r.file},
					{"channel_url",r.channel_url}, {"note",r.note}});
				if(!r.diagnostic.empty()) data.back()["recording_details"] = r.diagnostic;
				if(!r.archive.checked.empty())
					data.back()["archive"] = {{"live", r.archive.live}, {"access", r.archive.access}, {"checked", r.archive.checked}};
			}
			return data;
		}

		void restore(const nlohmann::json &data)
		{
			// Do not replace a damaged history with an empty list on next tick.
			unreadable = true;
			if(!data.is_array()) return;
			std::vector<recording> restored;
			std::unordered_set<std::string> known;
			bool interrupted = false;
			for(const auto &item : data)
			{
				for(auto field : {"id","started","channel","title","status","folder","file"})
				{
					auto it = item.find(field);
					if(it == item.end() || !it->is_string() ||
						it->get_ref<const std::string &>().find('\0') != std::string::npos) return;
				}
				recording r {item.at("id"), item.at("started"), item.at("channel"), item.at("title"),
					item.at("status"), item.at("folder"), item.at("file")};
				if(!valid_stream_id(r.id) || !known.insert(r.id).second) return;
				// Older rows have no channel URL. Never infer one from a display name.
				if(auto url = item.find("channel_url"); url != item.end() && url->is_string())
					{
					const auto &raw = url->get_ref<const std::string &>();
					r.channel_url = live_platform::channel_url(raw);
					if(r.channel_url.empty()) r.channel_url = queue_channel::web_link(raw, true);
				}
				if(auto note = item.find("note"); note != item.end() && note->is_string())
					r.note = note->get<std::string>();
				if(auto d = item.find("recording_details"); d != item.end() && d->is_string())
				{
					const auto &value = d->get_ref<const std::string &>();
					if(value.size() <= 4096 && value.find('\0') == value.npos) r.diagnostic = value;
				}
				if(auto a = item.find("archive"); a != item.end() && a->is_object())
				{
					auto field = [&](const char *key) {
						auto value = a->find(key);
						return value != a->end() && value->is_string() ? value->get<std::string>() : std::string{};
					};
					archive_info info {field("live"), field("access"), field("checked")};
					if((info.live.empty() || archive_info::valid_live(info.live)) &&
						(info.access.empty() || archive_info::valid_access(info.access)) &&
						(!info.live.empty() || !info.access.empty()) && info.checked.size() == 16 &&
						info.checked.find_first_not_of("0123456789- :") == std::string::npos)
						r.archive = std::move(info);
				}
				if(r.active()) { r.status = "Interrupted"; interrupted = true; }
				restored.push_back(std::move(r));
			}
			items = std::move(restored);
			unreadable = false;
			dirty = interrupted;
			++revision;
		}
	};
}
