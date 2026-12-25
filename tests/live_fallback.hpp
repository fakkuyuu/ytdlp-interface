#pragma once
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>
#include <iostream>
#ifdef _WIN32
#include "../ytdlp-interface/live_win.hpp"
#endif

inline void test_live_fallback()
{
	using namespace live_watch;
	const auto url = normalize("@%E3%81%82-test");
	const std::string id = "t0000000029";
	monitor m;
	m.cfg.add(url);
	m.cfg.custom = {true, true, "--write-thumbnail"};
	tools bin {"yt-dlp.exe", "", "http://localhost:8080", "firefox", "", true};
	std::vector<request> calls;
	std::vector<token> tokens;
	std::deque<std::promise<result>> replies;
	auto tick = [&](int t) {
		m.tick(instant{} + seconds(t), "12:00:00", [&](const request &r, token state) {
			calls.push_back(r);
			tokens.push_back(state);
			return replies.emplace_back().get_future();
		});
	};
	auto has = [](const auto &args, const char *option) {
		return std::find(args.begin(), args.end(), option) != args.end();
	};
	result missing, live;
	missing.error = "ERROR: [youtube:tab] @test: This channel does not have a streams tab";
	live.ok = true;
	live.parse_entry(R"({"id":"t0000000029","channel":"Test","title":"Live","live_status":"is_live"})");
	tick(0);
	assert(calls.size() == 1 && calls[0].args(bin, m.cfg).back() == url + "/streams");
	replies[0].set_value(missing);
	tick(1);
	assert(calls.size() == 2 && m.scanning(url, true) && !m.recordings());
	const auto probe = calls.back();
	assert(probe.scan() && probe.url == url && probe.direct_live && !probe.archive());
	const auto args = probe.args(bin, m.cfg);
	assert(args.back() == url + "/live" && args[args.size()-2] == "--");
	for(auto s : {"--simulate", "--skip-download", "--no-playlist", "--no-wait-for-video",
		"--print", "%(.{id,title,channel,uploader,live_status,is_live})j", "--proxy", "quickjs"})
		assert(has(args, s));
	for(auto s : {"--flat-playlist", "--live-from-start", "--write-thumbnail", "--cookies-from-browser"})
		assert(!has(args, s));
	m.cfg.scan_cookies = true;
	assert(has(probe.args(bin, m.cfg), "firefox"));
	replies[1].set_value(live);
	tick(2);
	assert(calls.size() == 3 && !m.scanning(url) && m.recordings(url) == 1 && m.log.items.size() == 1);
	assert(calls[2].video.id == id && calls[2].from_start && !calls[2].direct_live);
	assert(has(calls[2].args(bin, m.cfg), "--write-thumbnail"));
	assert(calls[2].args(bin, m.cfg).back() == video_url(id) && m.video_link(url) == video_url(id));
	tick(59);
	assert(calls.size() == 3);
	tick(60);
	assert(calls.size() == 4 && !calls.back().direct_live);
	replies[3].set_value(missing);
	tick(61);
	replies[4].set_value(live);
	tick(62);
	assert(calls.size() == 5 && m.recordings(url) == 1 && m.log.items.size() == 1);
	result saved;
	saved.ok = saved.saved = true;
	saved.file_bytes = 12345;
	replies[2].set_value(saved);
	tick(63);
	tick(120);
	replies[5].set_value(live);  // Tab returned. The saved video must not start again.
	tick(121);
	const auto &row = m.rows.at(url);
	assert(!row.no_tab && !row.error && !m.recordings() && calls.size() == 6 && m.seen(id));

	for(auto status : {"is_upcoming", "post_live", "was_live", "not_live"})
	{
		m.rows.at(url).due = {};
		tick(122);
		replies.back().set_value(missing);
		tick(123);
		result other;
		other.ok = true;
		other.parse_entry(json{{"id","aaaaaaaaaaa"},{"live_status",status},{"is_live",true}}.dump());
		replies.back().set_value(other);
		tick(124);
		assert(!row.error && row.no_tab && !m.recordings() && !m.scanning(url));
	}
	// Neither an empty streams list nor network failures should double the work.
	for(auto error : {"", "ERROR: HTTP Error 429", "Check timed out"})
	{
		m.rows.at(url).due = {};
		tick(125);
		result page;
		page.error = error;
		page.ok = page.error.empty();
		replies.back().set_value(page);
		tick(126);
		assert(!m.scanning(url) && !row.no_tab && row.error == !page.ok);
	}

	tick(185);
	replies.back().set_value(missing);
	tick(186);
	assert(m.scanning(url, true));
	replies.back().set_value(missing);  // No recursive fallback, even on a repeated tab error.
	tick(187);
	assert(row.error && !m.scanning(url) && row.check_detail.starts_with("Check failed: /live"));
	tick(245);
	replies.back().set_value(missing);
	tick(246);
	auto paused = m.cfg;
	paused.channels[0].enabled = false;
	m.apply(paused);
	assert(tokens.back()->stop);
	live.live.front().id = "aaaaaaaaaaa";
	replies.back().set_value(live);
	tick(247);
	assert(!m.recordings() && !m.scanning(url) && m.log.items.size() == 1);
#ifdef _WIN32
	std::wstring self(32768, 0);
	self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
	bin.exe = std::filesystem::path(self).string();
	request check {normalize("@probe29")};
	auto invoke = [&] { return run(check, check.args(bin, m.cfg), std::make_shared<control>()); };
	const auto no_tab = invoke();
	assert(!no_tab.ok && missing_streams_tab(no_tab.error));
	check.direct_live = true;
	const auto found = invoke();
	assert(found.ok && found.live.size() == 1 && found.live.front().id == id && !found.saved);
#endif
	std::cout << "No tab fallback: /streams -> /live, duplicate prevention, idle, pause and tab recovery passed\n";
}
