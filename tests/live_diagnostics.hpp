#pragma once
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>
#ifdef _WIN32
#include "../ytdlp-interface/live_win.hpp"
#endif

inline void test_recording_diagnostics()
{
	using namespace live_watch;
	const auto encoded = "@%E3%81%82%E3%81%84-test";
	assert(display_handle(encoded) == "@あい-test");
	for(const auto &bad : {"@bad%0A", "@bad%2f", "@bad%ZZ", "@bad%C0%AC", "@bad%E3", "@%FF", "@foo%"})
		assert(display_handle(bad) == bad);
	assert(normalize(encoded) == std::string("https://www.youtube.com/") + encoded);
	const std::string id = "0123456789_";
	const auto missing = "ERROR: [youtube:tab] @example: This channel does not have a streams tab";
	monitor m;
	m.cfg.add(encoded);
	auto url = m.cfg.channels[0].url;
	std::promise<result> reply;
	std::vector<request> calls;
	auto tick = [&](int t) {
		m.tick(instant{} + seconds(t), "12:34:56", [&](const request &r, token state) {
			calls.push_back(r);
			if(!r.scan()) state->opened = true;
			reply = std::promise<result>{};
			return reply.get_future();
		}, "2026-01-01 12:34");
	};
	tick(0);
	result page;
	page.ok = true;
	page.entries = 1;
	page.live.push_back({id, "Example stream"});
	reply.set_value(page);
	tick(1);
	assert(m.log.items[0].channel == "@あい-test" && m.recordings() == 1);
	assert(m.log.items[0].channel_url == url);
	result rec;
	rec.saved = true;
	rec.file_bytes = 1000000;
	rec.file = "X:\\Media\\file.mkv";
	rec.trace.exit_code = 1;
	rec.error = "ERROR: Did not get any data blocks";
	rec.trace.observe(rec.error, true, false);
	rec.trace.observe("WARNING: [youtube] example: Video is no longer live. Retrying", true, false);
	rec.trace.observe("WARNING: [youtube] example: Video is no longer live. Giving up", true, false);
	reply.set_value(rec);
	tick(2);
	const auto &row = m.rows.at(url);
	auto saved = row.detail;
	assert(saved.starts_with("File + error") && m.seen(id) && !m.recordings());
	const auto report = m.log.items.front().report();
	assert(report.find("yt-dlp exit: 1") != report.npos && report.find("File found") != report.npos);
	assert(report.find(rec.error) != report.npos && report.find("Video is no longer live") != report.npos);
	assert(report.find("X:\\Media") == report.npos && report.find("Example stream") == report.npos);
	tick(60);
	result no_tab;
	no_tab.error = missing;
	reply.set_value(no_tab);
	tick(61);
	assert(row.no_tab && !row.error && row.check_detail.starts_with("No streams tab"));
	assert(row.detail == saved && m.log.items[0].report() == report);
	assert(calls.back().direct_live && m.scanning(url, true));
	result not_live;
	not_live.error = "ERROR: [youtube:tab] @example: The channel is not currently live";
	reply.set_value(not_live);
	tick(62);
	assert(!row.error && row.no_tab && row.check_detail.find("/live: not live") != std::string::npos);
	assert(row.detail == saved && m.log.items[0].report() == report);
	tick(120);
	assert(!calls.back().direct_live);
	result offline;
	offline.error = "ERROR: Check timed out";
	reply.set_value(offline);
	tick(121);
	assert(row.error && !row.no_tab && row.detail == saved && row.check_detail.starts_with("Check failed:"));
	tick(180);
	reply.set_value(page);
	tick(181);
	assert(calls.size() == 6 && !m.recordings() && !row.error && !row.no_tab && row.check_detail.empty());
	assert(row.detail == saved);
	m.log.items.front().archive = {{}, "removed", "2026-01-02 09:15"};
	recording_history restored;
	auto snapshot = m.log.encode();
	restored.restore(json::parse(snapshot.dump()));
	assert(restored.items.size() == 1 && restored.items[0].report() == report);
	assert(restored.items[0].archive.label() == "Removed" && restored.items[0].status == "File + error");
	snapshot[0].erase("recording_details");
	restored.restore(snapshot);
	assert(restored.items[0].diagnostic.empty() && restored.items[0].report().find("No exit details") != report.npos);
	snapshot[0]["recording_details"] = json::array();
	restored.restore(snapshot);
	assert(!restored.unreadable && restored.items[0].status == "File + error");

	recording_trace trace;
	trace.exit_code = 1;
	trace.observe("ERROR: bad https://example.org/private-key", false, false);
	trace.observe("ERROR: Authorization: Bearer private-key", true, false);
	trace.observe("WARNING: file C:\\Users\\private-key", true, false);
	trace.observe("ERROR: HTTP Error 403: Forbidden https://example.org/private-key", true, true);
	trace.observe("[download] Skipping fragment 12 ...", true, false);
	const auto redacted = trace.describe(true, true, true, {});
	assert(redacted.find("private-key") == redacted.npos);
	assert(redacted.find("After save - ERROR: HTTP Error 403") != redacted.npos && trace.skipped);
	assert(recording_trace::message("x\xff") == "Unrecognized diagnostic");
	assert(recording_trace::message("unusual plugin failure") == "unusual plugin failure");
	assert(!recording_trace{}.ended);
#ifdef _WIN32
	std::wstring self(32768, 0);
	self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
	tools bin;
	bin.exe = std::filesystem::path(self).string();
	request r{url, {"zzzzzzzzz27", "Test recording"}, true};
	auto args = r.args(bin, settings{});
	auto out = run(r, args, std::make_shared<control>());
	assert(!out.ok && out.saved && out.file_bytes && out.trace.exit_code == 1);
	assert(out.trace.ended && out.trace.errors.size() == 1 && out.error == rec.error);
	assert(out.trace.describe(true, out.saved, true, out.error).find(rec.error) != std::string::npos);
	std::cout << "Recording history: nonzero exit with verified file, end warning and later missing tab passed" << std::endl;
#endif
}
