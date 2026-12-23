#pragma once
#include "live_win.hpp"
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
}

void GUI::live_tick()
{
	live_init();
	if(!live || live_settings_error) return;
	auto &watch = *live;
	if(watch.cfg.channels.empty() && !watch.recordings() && !live_enabled && !watch.dirty) return;
	SYSTEMTIME t {};
	GetLocalTime(&t);
	char stamp[16] {};
	std::snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d", int(t.wHour), int(t.wMinute), int(t.wSecond));
	auto launch = [&](const live_watch::request &req, live_watch::token state)
	{
		live_watch::tools bin;
		bin.exe = nana::to_utf8(conf.ytdlp_path.wstring());
		bin.ffmpeg = nana::to_utf8(conf.ffmpeg_path.wstring());
		if(conf.cb_proxy) bin.proxy = nana::to_utf8(conf.proxy);
		if(conf.com_cookies && conf.com_cookies < com_cookies_options.size())
			bin.browser = nana::to_utf8(com_cookies_options[conf.com_cookies]) + conf.cookie_options;
		else if(conf.cb_cookies) bin.cookies = nana::to_utf8(conf.cookies_path.wstring());
		std::error_code ec;
		bin.quickjs = !req.scan() && fs::exists(conf.ytdlp_path.parent_path() / "qjs.exe", ec);
		auto args = req.args(bin, watch.cfg);
		return std::async(std::launch::async, [req, args = std::move(args), state] {
			return live_watch::run(req, args, state);
		});
	};
	try { watch.tick(live_watch::clock_type::now(), stamp, launch); }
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
	const auto count = std::count_if(watch.cfg.channels.begin(), watch.cfg.channels.end(), [](auto &c) { return c.enabled; });
	const auto n = watch.recordings();
	live_enabled = count || n;
	const auto error = std::any_of(watch.rows.begin(), watch.rows.end(), [](auto &p){ return p.second.error; });
	const std::string label = n ? "REC " + std::to_string(n) :
		(count ? (error ? "Live ! " : "Live watch ") + std::to_string(count) : "Live watch");
	if(btn_live.caption() != label) btn_live.caption(label);
}

void GUI::fm_live(const std::vector<std::string> &links)
{
	using ::widgets::theme;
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
	fm.center(826, 576);
	fm.div(R"(vert margin=16
		<weight=28 <prompt weight=178><input><weight=8><addbtn weight=100>>
		<weight=12><channels><weight=8>
		<weight=30 <pausebtn weight=105><weight=8><removebtn weight=92><weight=8><checkbtn weight=110><weight=14><channelurl>>
		<weight=10><detail weight=42>
		<weight=8><weight=26 <folderlabel weight=90><folder><weight=10><browse weight=90><weight=8><openbtn weight=85>>
		<weight=12><weight=26 <every weight=78><duration weight=60><weight=7><unit weight=62><applybtn weight=75>
		<weight=14><beginning weight=225><weight=10><cookies>>
		<weight=12><weight=27 <argscheck weight=150><argsbox><weight=8><usecurrent weight=105><weight=8><saveargs weight=75>>
		<weight=6><weight=23 <skipsleep weight=172><argsnote>>
		<weight=12><weight=32 <hint><weight=10><closebtn weight=92>>)");
	::widgets::Label prompt {fm, "Channel URL or @handle"}, folderlabel {fm, "Save to"},
		every {fm, "Check every"}, unit {fm, "seconds"};
	::widgets::Textbox input {fm}, duration {fm};
	input.multi_lines(false);
	duration.multi_lines(false);
	duration.caption(std::to_string(watch.cfg.interval));
	duration.tooltip("15 to 86400 seconds. Click Set to apply.");
	::widgets::Button add {fm, "Add"}, pause {fm, "Pause"}, remove {fm, "Remove"},
		check {fm, "Check now"}, browse {fm, "Change..."}, open {fm, "Open"},
		apply {fm, "Set"}, closebtn {fm, "Close"};
	::widgets::cbox beginning {fm, "Try from start, then live edge"}, cookies {fm, "Use cookies for checks"};
	beginning.check(watch.cfg.from_start);
	cookies.check(watch.cfg.scan_cookies);
	beginning.tooltip("If starting at the beginning fails, retry from the current position.");
	cookies.tooltip("Use the cookies from Settings for channel checks too. Recordings already use them.");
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
	list.sortable(false);
	list.append_header("Channel", util::scale(198));
	list.append_header("State", util::scale(108));
	list.append_header("Checked", util::scale(80));
	list.append_header("Recording / last result", util::scale(378));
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
	fm.events().unload([&](const nana::arg_unload &arg) {
		if(arg_draft() == watch.cfg.custom) return;
		auto choice = MessageBoxW(owner, L"Save changes to the live recording arguments?",
			L"Live watch", MB_YESNOCANCEL | MB_ICONQUESTION);
		if(choice == IDCANCEL || (choice == IDYES && !save_options())) arg.cancel = true;
	});
	show_arg_state();
	auto selected = [&]() -> size_t {
		auto sel = list.selected();
		return sel.empty() ? SIZE_MAX : sel.front().item;
	};
	auto refresh = [&] {
		const auto &channels = watch.cfg.channels;
		auto pos = selected();
		const bool valid = pos < channels.size();
		pause.enabled(valid);
		remove.enabled(valid);
		check.enabled(valid && channels[pos].enabled && !watch.scanning(channels[pos].url));
		pause.caption(valid && !channels[pos].enabled ? "Resume" : "Pause");
		if(!valid)
		{
			channelurl.caption("");
			detail.caption(channels.empty() ? "Add a YouTube channel to start monitoring." : "Select a channel for details.");
		}
		for(size_t i = 0; i < channels.size(); ++i)
		{
			auto &c = channels[i];
			auto &s = watch.rows[c.url];
			auto rec = watch.activity(c.url);
			std::string mode = !rec.empty() ? (rec.starts_with("REC") ? "Recording" : rec.starts_with("Stopping") ? "Stopping" : "Starting") :
				!c.enabled ? "Paused" : watch.scanning(c.url) ? "Checking..." : s.error ? "Retrying" : "Watching";
			auto info = rec.empty() ? s.detail : rec;
			if(info.empty()) info = c.enabled ? "Waiting for a live stream" : "";
			if(i == pos)
			{
				channelurl.caption(c.url);
				detail.caption(info);
			}
			auto item = list.at(0).at(i);
			const auto name = s.name.empty() ? c.url.substr(c.url.find(".com/") + 5) : s.name;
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
	auto add_inputs = [&](const std::vector<std::string> &values) {
		if(!save_options()) return;
		auto next = watch.cfg;
		size_t pos = next.channels.size();
		for(auto &value : values) next.add(value);
		if(pos == next.channels.size())
		{
			warn(L"Enter a YouTube channel URL or @handle that is not already in the list.");
			return;
		}
		if(save(std::move(next))) { input.caption(""); rebuild(pos); }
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
		if(watch.recordings(ch.url) && MessageBoxW(owner, L"Stop this channel's recording? Partial files may be left on disk.",
			L"Live watch", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
		if(erase) next.channels.erase(next.channels.begin() + pos);
		else ch.enabled = !ch.enabled;
		if(save(std::move(next))) rebuild(pos);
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
	fm.collocate();
	rebuild(0);
	if(!links.empty()) add_inputs(links);
	nana::timer refresh_timer;
	refresh_timer.interval(std::chrono::milliseconds(500));
	refresh_timer.elapse([&] { refresh(); });
	refresh_timer.start();
	fm.modality();
	refresh_timer.stop();
}
