#pragma once

#include "live_win.hpp"
#include <functional>
#include <set>

namespace live_watch
{
	// All callbacks are owned by this modal dialog. Only refresh a visible
	// history when its revision changes, and keep selections by video ID.
	class history_view
	{
		enum class action { add, download, video, channel, folder, copy, remove };
		HWND owner;
		monitor &watch;
		DWORD &copied_sequence;
		std::filesystem::path path;
		std::function<std::string(const std::vector<std::string> &, bool)> enqueue;
		::widgets::Listbox table;
		::widgets::Label summary, info;
		::widgets::Button add, download, video, channel, folder, copy, remove;
		std::vector<recording> visible;
		size_t displayed = SIZE_MAX;
		bool rebuilding = false, busy = false;

		std::vector<recording> selected()
		{
			std::vector<recording> out;
			for(const auto &pos : table.selected())
				if(pos.item < visible.size()) out.push_back(visible[pos.item]);
			return out;
		}

		void update_selection()
		{
			if(rebuilding) return;
			const auto rows = selected();
			const bool any = !rows.empty();
			for(auto button : {&add,&download,&video,&folder,&copy}) button->enabled(any);
			channel.enabled(any && std::all_of(rows.begin(), rows.end(), [](const auto &r){return !r.channel_url.empty();}));
			remove.enabled(any && !watch.log.unreadable &&
				std::none_of(rows.begin(), rows.end(), [](const auto &r){ return r.active(); }));
			if(watch.log.unreadable)
				info.caption("Cannot read live-history.json. The file has been preserved.");
			else if(!any)
				info.caption(visible.empty() ? "No recordings yet." : "Select one or more rows. Right-click for actions.");
			else if(rows.size() > 1)
				info.caption(std::to_string(rows.size()) + " selected");
			else
			{
				const auto &r = rows.front();
				info.caption((r.note.empty() ? "" : r.note + "     ") + r.url() + (r.file.empty() ? "" : "     " + r.file));
			}
			info.tooltip(info.caption());
		}

		void open_selected(const std::vector<recording> &rows, action what)
		{
			namespace fs = std::filesystem;
			std::set<std::wstring> targets;
			size_t failed = 0;
			for(const auto &r : rows)
			{
				if(what == action::channel)
				{
					auto url = queue_channel::web_link(r.channel_url, true);
					if(!url.empty()) targets.insert(wide(url));
					else ++failed;
					continue;
				}
				if(what == action::video)
				{
					if(valid_id(r.id)) targets.insert(wide(r.url()));
					continue;
				}
				try
				{
					// Prefer yt-dlp's final output, including custom -P/-o paths.
					// Legacy IDs lack a path, so open the configured recording root.
					std::error_code ec;
					auto dir = r.file.empty() ? fs::path(wide(r.folder.empty() ? watch.cfg.folder : r.folder)) :
						fs::absolute(fs::path(wide(r.file)), ec).parent_path();
					if(!ec && fs::is_directory(dir, ec)) targets.insert(fs::absolute(dir).wstring());
					else ++failed;
				}
				catch(const std::exception &) { ++failed; }
			}
			if(targets.size() > 1)
			{
				auto msg = L"Open " + std::to_wstring(targets.size()) + (what == action::folder ? L" folders?" :
					what == action::channel ? L" channels in your browser?" : L" videos in your browser?");
				if(MessageBoxW(owner, msg.c_str(), L"Recording history",
					MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
			}
			for(const auto &target : targets)
				if(reinterpret_cast<INT_PTR>(ShellExecuteW(owner, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
					++failed;
			if(failed) info.caption("Could not open " + std::to_string(failed) + " of the selected items.");
		}

		void execute(action what)
		{
			auto rows = selected();
			if(rows.empty()) return;
			std::vector<std::string> ids;
			for(const auto &r : rows) ids.push_back(r.id);
			if(what == action::add || what == action::download)
			{
				info.caption(enqueue(ids, what == action::download));
				return;
			}
			if(what == action::copy)
			{
				std::wstring urls;
				for(const auto &r : rows)
				{
					if(!urls.empty()) urls += L"\r\n";
					urls += wide(r.url());
				}
				util::set_clipboard_text(owner, urls);
				if(util::get_clipboard_text() == urls)
				{
					copied_sequence = GetClipboardSequenceNumber();
					info.caption("Copied URLs: " + std::to_string(rows.size()));
				}
				else info.caption("Could not copy the URLs.");
				return;
			}
			if(what == action::remove)
			{
				if(watch.log.unreadable || std::any_of(rows.begin(), rows.end(), [](const auto &r){return r.active();})) return;
				auto prompt = L"Remove " + std::to_wstring(rows.size()) + L" item(s) from recording history?\n\n"
					L"Recorded files, watched channels and queue items will be kept.";
				if(MessageBoxW(owner, prompt.c_str(), L"Recording history",
					MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
				auto next = watch.log;
				next.remove(std::unordered_set<std::string>(ids.begin(), ids.end()));
				if(!queue_storage::write_json(path, next.encode()))
				{
					info.caption("Could not save history. Nothing was removed.");
					return;
				}
				next.dirty = false;
				watch.log = std::move(next);
				return;
			}
			open_selected(rows, what);
		}

		void run(action what)
		{
			if(busy) return;
			busy = true;
			execute(what);
			busy = false;
			refresh();
		}

		void context_menu(const nana::arg_mouse &arg)
		{
			if(busy || arg.button != nana::mouse::right_button) return;
			auto hit = table.cast(arg.pos);
			if(hit.empty() || hit.is_category()) return;
			auto item = table.at(hit);
			if(!item.selected())
			{
				table.at(0).select(false);
				item.select(true);
			}
			const auto rows = selected();
			if(rows.empty()) return;
			::widgets::Menu menu;
			menu.item_pixels(24);
			std::optional<action> choice;
			auto append = [&](const char *text, action what) {
				menu.append(text, [&choice, what](nana::menu::item_proxy) { choice = what; });
			};
			append("Add to queue", action::add);
			append("Download", action::download);
			menu.append_splitter();
			append("Open video", action::video);
			menu.append("Open channel", [&](nana::menu::item_proxy) { choice = action::channel; })
				.enabled(std::all_of(rows.begin(), rows.end(), [](const auto &r){ return !r.channel_url.empty(); }));
			append("Open folder", action::folder);
			append("Copy URL", action::copy);
			menu.append_splitter();
			menu.append("Remove", [&](nana::menu::item_proxy) { choice = action::remove; })
				.enabled(!watch.log.unreadable && std::none_of(rows.begin(), rows.end(), [](const auto &r){return r.active();}));
			busy = true;
			menu.popup_await(table, arg.pos.x, arg.pos.y);
			busy = false;
			if(choice) run(*choice);
		}
	public:
		history_view(themed_form &fm, monitor &watcher, DWORD &sequence, const std::filesystem::path &file,
			std::function<std::string(const std::vector<std::string> &, bool)> fn)
			: owner(fm.native_handle()), watch(watcher), copied_sequence(sequence), path(file), enqueue(std::move(fn)),
			  table(fm), summary(fm, ""), info(fm, ""), add(fm, "Add to queue", true), download(fm, "Download", true),
			  video(fm, "Open video", true), channel(fm, "Open channel", true),
			  folder(fm, "Open folder", true), copy(fm, "Copy URL", true), remove(fm, "Remove", true)
		{
			summary.text_align(nana::align::left, nana::align_v::center);
			info.text_align(nana::align::left, nana::align_v::center);
			table.sortable(false);
			table.append_header("Started (local)", util::scale(154));
			table.append_header("Channel", util::scale(168));
			table.append_header("Title", util::scale(312));
			table.append_header("Result", util::scale(126));
			table.scheme().item_height_ex = 7;
			table.set_deselect([](nana::mouse btn) { return btn == nana::mouse::left_button; });
			table.events().selected([this] { update_selection(); });
			table.events().mouse_up([this](const nana::arg_mouse &arg) { context_menu(arg); });
			add.tooltip("Add without starting, even if Start downloads on add is enabled.");
			download.tooltip("Use normal queue settings and download as soon as a slot is free.");
			channel.tooltip("Open the watched channel. Older recordings may have no channel link.");
			remove.tooltip("Remove history entries only. Keep all recordings on disk.");
			add.events().click([this] { run(action::add); });
			download.events().click([this] { run(action::download); });
			video.events().click([this] { run(action::video); });
			channel.events().click([this] { run(action::channel); });
			folder.events().click([this] { run(action::folder); });
			copy.events().click([this] { run(action::copy); });
			remove.events().click([this] { run(action::remove); });
			fm["history_summary"] << summary;
			fm["history_rows"] << table;
			fm["history_info"] << info;
			fm["history_add"] << add;
			fm["history_dl"] << download;
			fm["history_video"] << video;
			fm["history_channel"] << channel;
			fm["history_dir"] << folder;
			fm["history_copy"] << copy;
			fm["history_remove"] << remove;
		}

		void refresh()
		{
			if(busy || displayed == watch.log.revision) return;
			displayed = watch.log.revision;
			std::unordered_set<std::string> keep;
			for(const auto &r : selected()) keep.insert(r.id);
			rebuilding = true;
			table.auto_draw(false);
			table.clear();
			visible.assign(watch.log.items.rbegin(), watch.log.items.rend());
			for(const auto &r : visible)
			{
				table.at(0).append({r.started.empty() ? "-" : r.started, r.channel.empty() ? "-" : r.channel,
					r.title.empty() ? r.id : r.title, r.status == "Ended" ? "Unverified" : r.status});
				if(keep.contains(r.id)) table.at(0).back().select(true);
			}
			table.auto_draw(true);
			rebuilding = false;
			summary.caption("Recordings: " + std::to_string(visible.size()) +
				"      Newest first. Download uses the normal queue settings.");
			update_selection();
		}
	};
}
