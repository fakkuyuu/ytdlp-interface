#pragma once
#include "live_win.hpp"
#include "live_drop.hpp"
#include "live_history_ui.hpp"
#include "queue_columns.hpp"
#include <nana/gui/widgets/tabbar.hpp>
#include <nana/gui/filebox.hpp>

// Included once, from gui_make.cpp. The main timer keeps watching even when
// the manager window is closed or the main window is minimized.
void GUI::live_init()
{
	if(live || confpath.empty()) return;
	live = std::make_shared<live_watch::monitor>();
	auto root = confpath.parent_path();
	auto file = root / "live-watch.json";
	std::error_code ec;
	if(fs::exists(file, ec))
	{
		try { live->apply(live_watch::settings::decode(queue_storage::read_json(file))); }
		catch(...) { live_settings_error = true; }
	}
	else if(ec) live_settings_error = true;
	if(live_settings_error) btn_live.caption("Live: error");
	if(fs::exists(root / "live-saved.json", ec))
		live->restore_saved(queue_storage::read_json(root / "live-saved.json"));
	auto history_file = root / "live-history.json";
	if(fs::exists(history_file, ec)) live->log.restore(queue_storage::read_json(history_file));
	else if(ec) live->log.unreadable = true;
	else live->log.import_ids(live->history());
	live_save_log();
}

void GUI::live_save_log()
{
	auto &book = live->log;
	if(!book.dirty || book.unreadable) return;
	if(!queue_storage::write_json(confpath.parent_path() / "live-history.json", book.encode()))
	{
		tmsg_parent = *this;
		tmsg_title = "Recording history";
		tmsg_text = "Could not save recording history. " + queue_storage::error_message();
	}
	else book.dirty = false;
}

live_watch::tools GUI::watch_tools(bool quickjs) const
{
	live_watch::tools bin;
	bin.exe = nana::to_utf8(conf.ytdlp_path.wstring());
	bin.ffmpeg = nana::to_utf8(conf.ffmpeg_path.wstring());
	if(conf.cb_proxy) bin.proxy = nana::to_utf8(conf.proxy);
	if(conf.com_cookies && conf.com_cookies < com_cookies_options.size())
		bin.browser = nana::to_utf8(com_cookies_options[conf.com_cookies]) + conf.cookie_options;
	else if(conf.cb_cookies) bin.cookies = nana::to_utf8(conf.cookies_path.wstring());
	std::error_code ec;
	bin.quickjs = quickjs && fs::exists(conf.ytdlp_path.parent_path() / "qjs.exe", ec);
	return bin;
}

void GUI::live_tick()
{
	live_init();
	if(!live || live_settings_error) return;
	auto &watch = *live;
	if(watch.cfg.channels.empty() && !watch.recordings() && !live_enabled && !watch.dirty && !watch.archives.active() && !watch.log.dirty) return;
	SYSTEMTIME t {};
	GetLocalTime(&t);
	char stamp[16] {};
	std::snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d", int(t.wHour), int(t.wMinute), int(t.wSecond));
	auto launch = [&](const live_watch::request &req, live_watch::token state)
	{
		auto args = req.args(watch_tools(!req.scan() || req.archive() || req.direct_live), watch.cfg);
		return std::async(std::launch::async, [req, args = std::move(args), state] {
			return live_watch::run(req, args, state);
		});
	};
	auto start_chat = [this](const live_watch::stream &video, const std::string &folder, const live_watch::live_arguments &profile) {
		const auto fallback = live_watch::default_watch_output_template();
		const auto output = profile.enabled ? live_watch::output_template_from_args(profile.text, fallback) : fallback;
		start_live_chat(video.id, video.title, folder, output, live_watch::video_url(video.id));
	};
	try { watch.tick(live_watch::clock_type::now(), stamp, launch, queue_columns::now(), start_chat); }
	catch(const std::exception &) { btn_live.caption("Live: error"); return; }
	if(watch.dirty)
	{
		watch.dirty = false;
		if(!queue_storage::write_json(confpath.parent_path() / "live-saved.json", watch.history()))
		{
			tmsg_parent = *this;
			tmsg_title = "Live watch";
			tmsg_text = "Could not save the list of recorded videos. " + queue_storage::error_message();
		}
	}
	if(watch.log.dirty && !watch.log.unreadable)
	{
		// Avoid a busy retry loop if the disk is unavailable.
		static size_t last_attempt = 0;
		if(last_attempt != watch.log.revision)
		{
			last_attempt = watch.log.revision;
			live_save_log();
		}
	}
	const auto count = std::count_if(watch.cfg.channels.begin(), watch.cfg.channels.end(), [](auto &c) { return c.enabled; });
	const auto n = watch.recordings();
	live_enabled = count || n;
	const auto error = std::any_of(watch.rows.begin(), watch.rows.end(), [](auto &p){ return p.second.error; });
	const std::string label = n ? "REC " + std::to_string(n) :
		(count ? (error ? "Live ! " : "Live watch ") + std::to_string(count) : "Live watch");
	if(btn_live.caption() != label) btn_live.caption(label);
}

std::string GUI::queue_recordings(const std::vector<std::string> &ids, bool download)
{
	if(!queue_loaded || g_exiting || clearing_completed || thr_queue_remove.joinable() ||
		thr_menu_start_stop.joinable() || queue_menu_open || queue_autostart_pending)
		return "Queue is busy. Try again shortly.";

	std::map<std::string, std::wstring> existing;
	for(size_t i = 0; i < lbq.size_categ(); ++i)
		for(auto item : lbq.at(i))
		{
			const auto &url = item.value<lbqval_t>().url;
			auto id = live_watch::queue_video_id(nana::to_utf8(url));
			if(!id.empty()) existing.emplace(id, url);
		}

	// Same queue insertion, metadata, download options and Undo as a paste.
	// These explicit actions override Start downloads on add only for new rows.
	auto batch = nlohmann::json::array();
	size_t skipped = 0, started = 0;
	lbq.auto_draw(false);
	for(const auto &id : ids)
	{
		if(!live_watch::valid_id(id)) { ++skipped; continue; }
		auto [pos, inserted] = existing.emplace(id, live_watch::wide(live_watch::video_url(id)));
		const auto &url = pos->second;
		if(inserted)
		{
			add_url(url, false, false, 0, false, &batch);
			pending_added_urls.remove(url);
		}
		else
		{
			auto item = lbq.item_from_value(url);
			if(!download || item == lbq.empty_item || item.checked() || !bottoms.contains(url) ||
				bottoms.at(url).started || !queue_columns::waiting_to_download(item.text(3)) ||
				std::find(pending_added_urls.begin(), pending_added_urls.end(), url) != pending_added_urls.end())
			{
				++skipped;
				continue;
			}
		}
		if(download)
		{
			pending_added_urls.push_back(url);
			++started;
		}
	}
	lbq.auto_draw(true);
	if(!batch.empty())
	{
		record_additions(batch);
		queue_save();
		adjust_lbq_headers();
	}
	std::string message = download ? "Scheduled for download: " + std::to_string(started) :
		"Added to queue: " + std::to_string(batch.size());
	if(skipped) message += "    Already in queue / skipped: " + std::to_string(skipped);
	return message;
}

void GUI::fm_live(const std::vector<std::string> &links, bool show_history)
{
	using ::widgets::theme;
	if(live_dialog_open) return;
	struct dialog_scope
	{
		bool &active;
		explicit dialog_scope(bool &flag) : active(flag) { active = true; }
		~dialog_scope() { active = false; }
	} scope {live_dialog_open};
	live_init();
	if(!live || live_settings_error)
	{
		MessageBoxW(hwnd, L"Cannot read live-watch.json. Your existing settings have not been replaced.",
			L"Live watch", MB_ICONERROR);
		return;
	}
	auto &watch = *live;
	if(watch.cfg.folder.empty())
	{
		const auto root = conf.outpath.empty() ? appdir : conf.outpath;
		watch.cfg.folder = nana::to_utf8((root / "Live").wstring());
	}

	themed_form fm {nullptr, *this, {}, nana::appear::decorate<nana::appear::sizable>{}};
	fm.caption("Live watch - YouTube");
	fm.bgcolor(theme::fmbg);
	fm.center(982, 636);
	fm.div(R"(vert margin=16
		<live_tabs weight=28><weight=10>
		<watchpage vert
		<weight=28 <prompt weight=178><input><weight=8><addbtn weight=100>>
		<weight=12><channels><weight=8>
		<weight=30 <gochannel weight=128><weight=8><gostreams weight=122><weight=8><govideo weight=136>
		<><checkbtn weight=110><weight=8><pausebtn weight=94><weight=8><removebtn weight=92>>
		<weight=6><channelurl weight=22><detail weight=42>
		<weight=8><weight=26 <folderlabel weight=90><folder><weight=10><browse weight=90><weight=8><openbtn weight=85>>
		<weight=12><weight=26 <every weight=78><duration weight=60><weight=7><unit weight=62><applybtn weight=75>
		<weight=14><beginning weight=225><weight=10><cookies>>
		<weight=12><weight=27 <argscheck weight=150><argsbox><weight=8><usecurrent weight=105><weight=8><saveargs weight=75>>
		<weight=6><weight=23 <skipsleep weight=172><argsnote>>
		>
		<historypage vert
			<weight=30 <history_summary><weight=8><archive_check weight=146><weight=6><archive_all weight=106>
			<weight=6><archive_stop weight=78>><weight=8><history_rows><weight=6><history_info weight=42><weight=6>
			<weight=90 <history_trace><weight=8><vert weight=126 <history_details weight=30><>>><weight=8>
			<weight=30 <history_add weight=122><weight=6><history_dl weight=100><weight=12>
			<history_video weight=102><weight=6><history_channel weight=120><weight=6><history_dir weight=104>
			<weight=6><history_copy weight=95><><history_remove weight=86>>
		>
		<weight=12><weight=32 <hint><weight=10><closebtn weight=92>>)");
	nana::tabbar<int> tabs {fm};
	tabs.toolbox(nana::tabbar<int>::kits::close, false);
	tabs.toolbox(nana::tabbar<int>::kits::list, false);
	tabs.events().removed([](const nana::arg_tabbar_removed<int> &e) { e.remove = false; });
	tabs.push_back("Channels");
	tabs.push_back("Recording history");
	tabs.bgcolor(theme::fmbg);
	for(size_t i : {0, 1})
	{
		tabs.tab_bgcolor(i, theme::lbbg);
		tabs.tab_fgcolor(i, theme::lbfg);
	}
	fm["live_tabs"] << tabs;
	live_watch::history_view recordings {fm, watch, live_clipboard, confpath.parent_path() / "live-history.json",
		[this](const auto &ids, bool download) { return queue_recordings(ids, download); }};
	::widgets::Label prompt {fm, "Channel URL or @handle"}, folderlabel {fm, "Save to"},
		every {fm, "Check every"}, unit {fm, "seconds"};
	::widgets::Textbox input {fm}, duration {fm};
	input.multi_lines(false);
	input.tooltip("Type a channel URL or @handle, or drag a YouTube channel link anywhere onto Live watch.");
	duration.multi_lines(false);
	duration.caption(std::to_string(watch.cfg.interval));
	duration.tooltip("15 to 86400 seconds. Click Set to apply.");
	::widgets::Button add {fm, "Add"}, pause {fm, "Pause"}, remove {fm, "Remove"},
		gochannel {fm, "Open channel"}, gostreams {fm, "Open streams"}, govideo {fm, "Open video"},
		check {fm, "Check now"}, browse {fm, "Change..."}, open {fm, "Open"},
		apply {fm, "Set"}, closebtn {fm, "Close"};
	::widgets::cbox beginning {fm, "Try from start, then live edge"}, cookies {fm, "Use cookies for checks"};
	beginning.check(watch.cfg.from_start);
	cookies.check(watch.cfg.scan_cookies);
	beginning.tooltip("If starting at the beginning fails, retry from the current position.");
	cookies.tooltip("Use cookies from Settings for channel and archive checks. Recordings already use them.");
	::widgets::cbox argscheck {fm, "Custom arguments"}, skipsleep {fm, "Skip sleep options"};
	::widgets::Combox argsbox {fm};
	::widgets::Button usecurrent {fm, "Use current"}, saveargs {fm, "Save"};
	::widgets::Label argsnote {fm, "Applies to new recordings only. The start position is controlled above."};
	argscheck.check(watch.cfg.custom.enabled);
	skipsleep.check(watch.cfg.custom.skip_sleep);
	// Copy strings, never bind either combo to the other one's selection.
	for(size_t i = 0; i < com_args.the_number_of_options(); ++i)
		argsbox.push_back(com_args.text(i));
	argsbox.editable(true);
	argsbox.caption(watch.cfg.custom.text);
	argsbox.tooltip("Pick a saved set or type yt-dlp options. Use double quotes for paths with spaces.");
	usecurrent.tooltip("Copy the main window's current arguments here. Editing this copy will not affect the queue.");
	skipsleep.tooltip("Ignore sleep interval, request and subtitle delays for recordings, including the sleep preset.");
	saveargs.tooltip("Save the live-only arguments for all monitored channels.");
	nana::label folder {fm}, detail {fm}, channelurl {fm}, hint {fm};
	for(auto label : {&folder, &detail, &channelurl, &hint})
	{
		label->fgcolor(theme::lbfg);
		label->bgcolor(theme::fmbg);
		label->text_align(nana::align::left, nana::align_v::center);
	}
	hint.caption("Monitoring continues while the app is open. Enabled channels resume on next launch.");
	::widgets::Listbox list {fm};
	list.enable_single(true, false);
	list.set_deselect([](nana::mouse btn) { return btn == nana::mouse::left_button; });
	list.sortable(false);
	list.append_header("Channel", util::scale(198));
	list.append_header("State", util::scale(108));
	list.append_header("Checked", util::scale(80));
	list.append_header("Recording / last result", util::scale(534));
	list.scheme().item_height_ex = 7;
	auto owner = reinterpret_cast<HWND>(fm.native_handle());
	auto warn = [&](const wchar_t *message) { MessageBoxW(owner, message, L"Live watch", MB_ICONWARNING); };
	auto update_folder = [&] {
		folder.caption(watch.cfg.folder);
		folder.tooltip(watch.cfg.folder);
	};
	update_folder();
	auto save = [&](live_watch::settings next) {
		if(!queue_storage::write_json(confpath.parent_path() / "live-watch.json", next.encode(), 2))
		{
			warn(L"Could not save live-watch.json. Changes were not applied.");
			return false;
		}
		watch.apply(std::move(next));
		live_tick();
		return true;
	};
	auto arg_draft = [&] {
		return live_watch::live_arguments {argscheck.checked(), skipsleep.checked(), argsbox.caption()};
	};
	auto show_arg_state = [&] {
		auto dirty = arg_draft() != watch.cfg.custom;
		saveargs.enabled(dirty);
		argsnote.caption(dirty ? "Unsaved changes. Save to apply to the next recording." :
			argscheck.checked() ? "Saved for new recordings. The start position is controlled above." :
			"Using Live watch defaults. Channel checks never use custom arguments.");
	};
	auto save_options = [&]() -> bool {
		auto next = watch.cfg;
		next.custom = arg_draft();
		if(next.custom == watch.cfg.custom) return true;
		try { (void)next.custom.options(); }
		catch(const std::invalid_argument &e) { warn(live_watch::wide(e.what()).c_str()); return false; }
		if(!save(std::move(next))) return false;
		show_arg_state();
		return true;
	};
	argscheck.events().checked(show_arg_state);
	skipsleep.events().checked(show_arg_state);
	argsbox.events().selected([&] {
		argscheck.check(!argsbox.caption().empty());
		show_arg_state();
	});
	argsbox.events().text_changed([&] {
		if(argsbox.caption() != watch.cfg.custom.text) argscheck.check(!argsbox.caption().empty());
		show_arg_state();
	});
	usecurrent.events().click([&] {
		auto text = com_args.caption();
		if(text.empty()) { warn(L"The Custom arguments field in the main window is empty."); return; }
		argsbox.caption(text);
		argscheck.check(true);
		show_arg_state();
	});
	saveargs.events().click([&] { save_options(); });
	show_arg_state();
	auto selected = [&]() -> size_t {
		auto sel = list.selected();
		return sel.empty() ? SIZE_MAX : sel.front().item;
	};
	auto selected_link = [&]() -> std::string {
		auto pos = selected();
		return pos < watch.cfg.channels.size() ? watch.cfg.channels[pos].url : std::string{};
	};
	auto open_link = [&](const std::string &url) {
		if(url.empty()) return;
		auto target = live_watch::wide(url);
		if(reinterpret_cast<INT_PTR>(ShellExecuteW(owner, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
			warn(L"Cannot open the link in your browser.");
	};
	auto update_links = [&] {
		const auto url = selected_link();
		const auto video = watch.video_link(url);
		gochannel.enabled(!url.empty());
		gostreams.enabled(!url.empty());
		govideo.enabled(!video.empty());
		const std::string text = !video.empty() && !watch.recordings(url) ? "Open last video" : "Open video";
		if(govideo.caption() != text) govideo.caption(text);
	};
	gochannel.tooltip("Open the selected channel in your browser. You can also double-click the row.");
	gostreams.tooltip("Show this channel's live, upcoming and past streams on YouTube.");
	govideo.tooltip("Open the current recording or the last watched video, even if saving failed.");
	gochannel.events().click([&] { open_link(selected_link()); });
	gostreams.events().click([&] {
		auto url = selected_link();
		if(!url.empty()) open_link(url + "/streams");
	});
	govideo.events().click([&] { open_link(watch.video_link(selected_link())); });
	list.events().selected([&] { update_links(); });
	list.events().dbl_click([&](const nana::arg_mouse &arg) {
		auto hit = list.cast(arg.pos);
		if(arg.is_left_button() && !hit.empty() && !hit.is_category() && hit.item < watch.cfg.channels.size())
			open_link(watch.cfg.channels[hit.item].url);
	});
	list.events().mouse_up([&](const nana::arg_mouse &arg) {
		if(arg.button != nana::mouse::right_button) return;
		auto hit = list.cast(arg.pos);
		if(hit.empty() || hit.is_category() || hit.item >= watch.cfg.channels.size()) return;
		list.at(hit).select(true);
		const auto url = watch.cfg.channels[hit.item].url;
		const auto video = watch.video_link(url);
		// Capture the exact broadcast before entering the menu's nested event loop.
		std::string target;
		::widgets::Menu menu;
		menu.item_pixels(24);
		menu.append("Open channel", [&](nana::menu::item_proxy) { target = url; });
		menu.append("Open streams", [&](nana::menu::item_proxy) { target = url + "/streams"; });
		menu.append(!watch.recordings(url) && !video.empty() ? "Open last video" : "Open video",
			[&](nana::menu::item_proxy) { target = video; }).enabled(!video.empty());
		menu.popup_await(list, arg.pos.x, arg.pos.y);
		open_link(target);
	});
	auto refresh = [&] {
		const auto &channels = watch.cfg.channels;
		auto pos = selected();
		const bool valid = pos < channels.size();
		update_links();
		pause.enabled(valid);
		remove.enabled(valid);
		check.enabled(valid && channels[pos].enabled && !watch.scanning(channels[pos].url));
		pause.caption(valid && !channels[pos].enabled ? "Resume" : "Pause");
		if(!valid)
		{
			channelurl.caption("");
			detail.tooltip("");
			detail.caption(channels.empty() ? "Add a YouTube channel to start monitoring." : "Select a channel for details.");
		}
		for(size_t i = 0; i < channels.size(); ++i)
		{
			auto &c = channels[i];
			auto &s = watch.rows[c.url];
			auto rec = watch.activity(c.url);
			std::string mode = !rec.empty() ? (rec.starts_with("REC") ? "Recording" : rec.starts_with("Stopping") ? "Stopping" : "Starting") :
				!c.enabled ? "Paused" : watch.scanning(c.url, true) ? "Checking /live" : watch.scanning(c.url) ? "Checking..." :
				s.error ? "Check failed" : s.no_tab ? "Watching /live" : "Watching";
			auto info = rec.empty() ? s.detail : rec;
			if(info.empty() && i == pos)
				if(auto r = watch.log.latest(c.url))
					info = r->status + "  " + r->note + "  " + r->title;
			if(info.empty()) info = !s.check_detail.empty() ? s.check_detail : c.enabled ? "Waiting for a live stream" : "";
			if(i == pos)
			{
				auto label = c.url.substr(c.url.find(".com/") + 5);
				channelurl.caption("https://www.youtube.com/" + live_watch::display_handle(label));
				channelurl.tooltip(c.url);
				const auto description = s.check_detail.empty() || info == s.check_detail ? info :
					s.check_detail + "\n" + info;
				if(detail.caption() != description)
				{
					detail.caption(description);
					detail.tooltip(description);
				}
			}
			auto item = list.at(0).at(i);
			const auto name = live_watch::display_handle(s.name.empty() ? c.url.substr(c.url.find(".com/") + 5) : s.name);
			std::array<std::string, 4> cells {name, mode, s.checked, info};
			for(size_t col = 0; col < cells.size(); ++col)
				if(item.text(col) != cells[col]) item.text(col, cells[col]);
		}
	};
	auto rebuild = [&](size_t pos) {
		list.auto_draw(false);
		list.clear();
		for(size_t i = 0; i < watch.cfg.channels.size(); ++i) list.at(0).append({"", "", "", ""});
		if(!watch.cfg.channels.empty()) list.at(0).at((std::min)(pos, watch.cfg.channels.size()-1)).select(true);
		list.auto_draw(true);
		refresh();
	};
	auto add_inputs = [&](const std::vector<std::string> &values, bool dropped = false) -> bool {
		if(!save_options()) return false;
		auto next = watch.cfg;
		size_t pos = next.channels.size();
		for(auto &value : values) next.add(value);
		if(pos == next.channels.size())
		{
			if(dropped && !values.empty())
				for(size_t i = 0; i < next.channels.size(); ++i)
					if(next.channels[i].url == values.front())
					{
						list.at(0).at(i).select(true);
						list.scroll(true, list.at(0).at(i).pos());
						refresh();
						return true;
					}
			warn(L"Enter a YouTube channel URL or @handle that is not already in the list.");
			return false;
		}
		if(!save(std::move(next))) return false;
		if(!dropped) input.caption("");
		rebuild(pos);
		if(dropped) list.scroll(true, list.at(0).at(pos).pos());
		return true;
	};
	add.events().click([&] { add_inputs({input.caption()}); });
	input.events().key_press([&](const nana::arg_keyboard &arg) {
		if(arg.key == nana::keyboard::enter) add_inputs({input.caption()});
	});
	auto manage = [&](bool erase) {
		const auto pos = selected();
		if(pos >= watch.cfg.channels.size()) return;
		if(!erase && !watch.cfg.channels[pos].enabled && !save_options()) return;
		auto next = watch.cfg;
		auto &ch = next.channels[pos];
		const auto recording_ids = watch.recording_ids(ch.url);
		if(!recording_ids.empty() && MessageBoxW(owner, L"Stop this channel's recording? Partial files may be left on disk.",
			L"Live watch", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
		if(erase) next.channels.erase(next.channels.begin() + pos);
		else ch.enabled = !ch.enabled;
		if(save(std::move(next)))
		{
			for(const auto &id : recording_ids) stop_live_chat(id);
			rebuild(pos);
		}
	};
	remove.events().click([&] { manage(true); });
	pause.events().click([&] { manage(false); });
	check.events().click([&] {
		if(!save_options()) return;
		auto pos = selected();
		if(pos < watch.cfg.channels.size()) watch.rows[watch.cfg.channels[pos].url].due = {};
		live_tick();
		refresh();
	});
	auto set_interval = [&] {
		auto next = watch.cfg;
		next.interval = live_watch::interval_value(duration.caption());
		if(!next.interval) warn(L"Enter a number from 15 to 86400 seconds.");
		else save(std::move(next));
		duration.caption(std::to_string(watch.cfg.interval));
	};
	apply.events().click(set_interval);
	duration.events().key_press([&](const nana::arg_keyboard &arg) { if(arg.key == nana::keyboard::enter) set_interval(); });
	beginning.events().checked([&] {
		auto next = watch.cfg;
		next.from_start = beginning.checked();
		if(next.from_start != watch.cfg.from_start && !save(std::move(next))) beginning.check(watch.cfg.from_start);
	});
	cookies.events().checked([&] {
		auto next = watch.cfg;
		next.scan_cookies = cookies.checked();
		if(next.scan_cookies != watch.cfg.scan_cookies && !save(std::move(next))) cookies.check(watch.cfg.scan_cookies);
	});
	browse.events().click([&] {
		nana::folderbox fb {fm, fs::path(live_watch::wide(watch.cfg.folder))};
		fb.allow_multi_select(false);
		fb.title("Choose a folder for new recordings");
		auto chosen = fb();
		if(chosen.empty()) return;
		auto next = watch.cfg;
		next.folder = nana::to_utf8(fs::path(chosen.front()).wstring());
		if(save(std::move(next))) update_folder();
	});
	open.events().click([&] {
		std::error_code ec;
		auto path = fs::absolute(fs::path(live_watch::wide(watch.cfg.folder)), ec);
		if(!ec) fs::create_directories(path, ec);
		if(ec || !fs::is_directory(path, ec) ||
			reinterpret_cast<INT_PTR>(ShellExecuteW(owner, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
			warn(L"Cannot open the recording folder.");
	});
	closebtn.events().click([&] { fm.close(); });
	fm["prompt"] << prompt;
	fm["input"] << input;
	fm["addbtn"] << add;
	fm["channels"] << list;
	fm["gochannel"] << gochannel;
	fm["gostreams"] << gostreams;
	fm["govideo"] << govideo;
	fm["channelurl"] << channelurl;
	fm["pausebtn"] << pause;
	fm["removebtn"] << remove;
	fm["checkbtn"] << check;
	fm["detail"] << detail;
	fm["folderlabel"] << folderlabel;
	fm["folder"] << folder;
	fm["browse"] << browse;
	fm["openbtn"] << open;
	fm["every"] << every;
	fm["duration"] << duration;
	fm["unit"] << unit;
	fm["applybtn"] << apply;
	fm["beginning"] << beginning;
	fm["cookies"] << cookies;
	fm["argscheck"] << argscheck;
	fm["argsbox"] << argsbox;
	fm["usecurrent"] << usecurrent;
	fm["saveargs"] << saveargs;
	fm["skipsleep"] << skipsleep;
	fm["argsnote"] << argsnote;
	fm["hint"] << hint;
	fm["closebtn"] << closebtn;
	auto switch_page = [&](bool history) {
		fm.get_place().field_display("watchpage", !history);
		fm.get_place().field_display("historypage", history);
		hint.caption(history ? "was_live = processed. post_live = processing. Download uses normal queue settings. Remove clears history only." :
			"Monitoring continues while the app is open. Enabled channels resume on next launch.");
		fm.collocate();
		if(history) recordings.refresh();
	};
	tabs.activated(show_history ? 1 : 0);
	tabs.events().activated([&](const nana::arg_tabbar<int> &event) { switch_page(event.item_pos == 1); });
	switch_page(show_history);
	rebuild(0);
	if(!links.empty()) add_inputs(links);
	live_watch::drop_registration drops;
	const bool attached = drops.attach(owner, [&](const std::vector<std::string> &urls) {
		if(!IsWindowEnabled(owner)) return false;
		if(tabs.activated() != 0) tabs.activated(0);
		// A browser may also have copied this URL. Do not let focus restoration
		// add that same channel to the queue when the modal dialog closes.
		if(conf.cb_add_on_focus)
		{
			const auto sequence = GetClipboardSequenceNumber();
			auto copied = live_watch::normalize(nana::to_utf8(util::get_clipboard_text()));
			if(!copied.empty() && std::find(urls.begin(), urls.end(), copied) != urls.end())
				live_clipboard = sequence;
		}
		return add_inputs(urls, true);
	});
	if(!attached) hint.caption("Drag and drop unavailable. Paste a channel URL above and click Add.");
	fm.events().unload([&](const nana::arg_unload &arg) {
		if(arg_draft() != watch.cfg.custom)
		{
			auto choice = MessageBoxW(owner, L"Save changes to the live recording arguments?",
				L"Live watch", MB_YESNOCANCEL | MB_ICONQUESTION);
			if(choice == IDCANCEL || (choice == IDYES && !save_options())) arg.cancel = true;
		}
		if(!arg.cancel) drops.reset();
	});
	nana::timer refresh_timer;
	refresh_timer.interval(std::chrono::milliseconds(500));
	refresh_timer.elapse([&] { if(tabs.activated() == 1) recordings.refresh(); else refresh(); });
	refresh_timer.start();
	fm.modality();
	refresh_timer.stop();
}
