#pragma once
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>
#ifdef _WIN32
#include "../ytdlp-interface/live_win.hpp"
#endif

inline void test_live_watch()
{
	using namespace live_watch;
	settings cfg;
	assert(cfg.interval == 60 && cfg.from_start && !cfg.scan_cookies);
	cfg.folder = "C:\\Live test\\録画";
	assert(cfg.add(" @名前 "));
	assert(!cfg.add("https://www.youtube.com/@名前/streams?x=1"));
	assert(!cfg.add("https://www.youtube.com.evil.invalid/@x"));
	assert(!cfg.add("https://www.youtube.com/watch?v=abcdefghijk"));
	assert(!cfg.add("--exec not-a-command"));
	assert(!cfg.add("https://www.youtube.com/@a\n--help"));
	assert(settings::decode(cfg.encode()).encode() == cfg.encode());
	assert(!interval_value("1") && !interval_value("60s") && interval_value("20") == 20);
	result page;
	page.ok = true;
	for(auto status : {"was_live", "is_upcoming", "not_live", "post_live"})
		page.parse_entry(json{{"id","0123456789a"},{"live_status",status},{"is_live",true}}.dump());
	page.parse_entry("}{");
	page.parse_entry(R"({"id":"--exec","live_status":"is_live"})");
	page.parse_entry(R"({"id":"0123456789_","channel":"Test","title":"配信","live_status":"is_live"})");
	assert(page.live.size() == 1 && page.live.front().title == "配信" && page.channel_name == "Test");

	tools bin {"yt-dlp.exe", "C:\\ffmpeg", "", "firefox", ""};
	auto url = cfg.channels.front().url;
	auto has = [](const auto &args, auto s) { return std::find(args.begin(), args.end(), s) != args.end(); };
	request probe {url, {}, false};
	auto args = probe.args(bin, cfg);
	assert(args.back() == url + "/streams" && has(args,"--flat-playlist") && !has(args,"--cookies-from-browser"));
	request record {url, page.live.front(), true};
	args = record.args(bin, cfg);
	assert(has(args, "--live-from-start") && has(args, "live_status=is_live") && has(args, "firefox"));
	assert(args.back() == "https://www.youtube.com/watch?v=0123456789_");

	monitor m;
	cfg.add("@other");
	m.apply(cfg);
	std::vector<std::shared_ptr<std::promise<result>>> replies;
	std::vector<request> starts;
	std::vector<token> tokens;
	auto launch = [&](const request &r, token t) {
		starts.push_back(r);
		tokens.push_back(t);
		replies.push_back(std::make_shared<std::promise<result>>());
		return replies.back()->get_future();
	};
	auto tick = [&](int t) { m.tick(instant{} + seconds(t), "10:00:00", launch); };
	tick(0);
	assert(starts.size() == 2 && starts[0].scan() && starts[1].scan());
	replies[0]->set_value(page);
	replies[1]->set_value(page);
	tick(1);
	assert(starts.size() == 3 && m.recordings() == 1 && starts[2].from_start);
	result failed;
	failed.error = "DVR unavailable";
	replies[2]->set_value(failed);
	tick(2);
	assert(starts.size() == 4 && !starts[3].from_start && !starts[3].scan());
	tokens[3]->opened = true;
	assert(m.activity(url).starts_with("REC from now"));
	tick(59);
	assert(starts.size() == 4);
	tick(60);
	assert(starts.size() == 6);
	replies[4]->set_value(page);
	replies[5]->set_value(failed);
	tick(61);
	assert(starts.size() == 6 && m.recordings() == 1);
	result done;
	done.ok = done.saved = true;
	replies[3]->set_value(done);
	tick(62);
	assert(m.recordings() == 0 && m.dirty);
	monitor restored;
	restored.restore_saved(m.history());
	assert(restored.seen(page.live.front().id));
	tick(120);
	replies[6]->set_value(page);
	page.live.front().id = "zzzzzzzzzzz";
	replies[7]->set_value(page);
	tick(121);
	assert(starts.size() == 9 && starts[8].video.id == "zzzzzzzzzzz");
	cfg.channels[1].enabled = false;
	m.apply(cfg);
	assert(tokens[8]->stop);
	replies[8]->set_value(failed);
	tick(122);
	assert(m.recordings() == 0 && starts.size() == 9);
	tick(180);
	assert(starts.size() == 10 && starts.back().scan());
	m.shutdown();
	assert(tokens.back()->stop);
#ifdef _WIN32
	std::wstring path(32768, 0);
	path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
	bin.exe = std::filesystem::path(path).string();
	auto state = std::make_shared<control>();
	auto scan_result = run(probe, probe.args(bin,cfg), state);
	assert(scan_result.ok && scan_result.live.size() == 1);
	auto first = run(record, record.args(bin,cfg), state);
	assert(!first.ok && first.error.starts_with("ERROR:"));
	record.from_start = false;
	auto second = run(record, record.args(bin,cfg), state);
	assert(second.ok && second.saved && state->opened && state->bytes == 12345);
#endif
}
