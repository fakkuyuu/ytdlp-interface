#pragma once
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>

inline void test_live_archive()
{
	using namespace live_watch;
	const std::string a = "aaaaaaaaaaa", b = "bbbbbbbbbbb", c = "ccccccccccc", stamp = "2026-01-01 09:05";
	auto classify = [&](std::string state, std::string access) {
		return archive_info::classify(a, true, "LW_ARCHIVE:" + a + "|" + state + "|" + access, "", false, stamp);
	};
	auto error = [&](std::string text) { return archive_info::classify(a, false, {}, text, false, stamp); };
	assert(classify("was_live","public").label() == "was_live");
	assert(classify("was_live","unlisted").label() == "was_live (unlisted)");
	assert(classify("post_live","public").tone() == archive_tone::waiting);
	assert(classify("is_live","NA").tone() == archive_tone::active);
	assert(classify("was_live","subscriber_only").label() == "Members only");
	assert(classify("was_live","premium_only").label() == "Premium only");
	assert(classify("was_live","private").label() == "Private");
	assert(classify("not_live","public").label() == "Video");
	assert(error("ERROR: [youtube] test: Join this channel to get access to members-only content").access == "subscriber_only");
	assert(error("ERROR: この動画はメンバー限定です").access == "subscriber_only");
	assert(error("ERROR: Private video. Sign in if you have been granted access").access == "private");
	assert(error("ERROR: Video unavailable. This video has been removed by the uploader").access == "removed");
	assert(error("ERROR: この動画は削除されました").access == "removed");
	assert(error("ERROR: Video unavailable").access == "unavailable");
	assert(error("ERROR: HTTP Error 429: Too Many Requests").access == "rate_limited");
	assert(error("ERROR: Sign in to confirm your age").access == "age_restricted");
	assert(error("Check timed out").access == "failed");
	assert(error("failed to download webpage").tone() == archive_tone::unknown);
	assert(archive_info::classify(a, true, "LW_ARCHIVE:" + b + "|was_live|public", {}, false, stamp).access == "failed");
	assert(archive_info::classify(a, false, {}, "no formats", true, stamp).live == "post_live");

	settings cfg;
	cfg.custom = {true, true, "--write-comments --live-from-start --write-subs"};
	tools bin;
	bin.exe = "yt-dlp.exe";
	bin.browser = "firefox";
	bin.quickjs = true;
	bin.proxy = "http://127.0.0.1:1234";
	request req;
	req.archive_id = a;
	auto args = req.args(bin, cfg);
	auto has = [&](std::string s){ return std::find(args.begin(), args.end(), s) != args.end(); };
	assert(args.back() == video_url(a) && has("--simulate") && has("--no-playlist") && has("--skip-download"));
	assert(has("--js-runtimes") && has("--proxy") && !has("--cookies-from-browser"));
	for(auto s : {"--live-from-start", "--write-subs", "--write-comments", "--paths", "--flat-playlist", "--no-simulate"})
		assert(!has(s));
	cfg.scan_cookies = true;
	args = req.args(bin, cfg);
	assert(has("--cookies-from-browser") && has("firefox"));
	auto invalid = req;
	invalid.archive_id = "../bad";
	try { (void)invalid.args(bin, cfg); assert(false); } catch(const std::invalid_argument &) {}

	monitor watch;
	watch.log.import_ids(json::array({a,b}));
	watch.log.begin({c, stamp, "Channel", "Title", "Recording", "media", {}});
	auto original = watch.log.encode();
	assert(!original[0].contains("archive"));
	watch.log.dirty = false;
	std::promise<result> done;
	std::vector<std::string> calls;
	token running;
	launch_fn launch = [&](const request &r, token t) {
		assert(r.archive());
		calls.push_back(r.archive_id);
		running = t;
		done = std::promise<result>();
		return done.get_future();
	};
	auto now = instant{} + seconds(10);
	auto tick = [&]{ watch.tick(now, "09:05", launch, stamp); };
	tick();
	assert(calls.empty());
	watch.archives.begin(watch.log, {a,b,b,c});
	tick();
	tick();
	assert(calls.size() == 1 && watch.archives.checking(b) && !watch.seen(b));
	result ready;
	ready.ok = true;
	ready.archive_line = "LW_ARCHIVE:" + b + "|was_live|public";
	done.set_value(ready);
	tick();
	assert(watch.log.dirty && watch.log.items[1].archive.live == "was_live");
	assert(watch.log.items[1].status == "Saved (ID)" && watch.log.items[2].active());
	assert(watch.history().empty() && watch.rows.empty());
	now += seconds(2);
	tick();
	assert(calls.size() == 2 && calls.back() == a);
	result denied;
	denied.error = "ERROR: Private video. Sensitive details";
	done.set_value(denied);
	tick();
	assert(!watch.archives.active() && watch.log.items[0].archive.access == "private");
	auto data = watch.log.encode();
	assert(data.dump().find("Sensitive details") == std::string::npos);
	recording_history restored;
	restored.restore(data);
	assert(!restored.unreadable && restored.items[1].archive.checked == stamp);
	assert(restored.items[0].archive.label() == "Private");
	data[1]["archive"]["access"] = 5;
	restored.restore(data);
	assert(!restored.unreadable && restored.items.size() == 3);

	watch.archives.begin(watch.log, {b});
	tick();
	watch.archives.stop();
	assert(running->stop);
	done.set_value(denied);
	tick();
	assert(!watch.archives.active() && watch.log.items[1].archive.live == "was_live");
	watch.archives.begin(watch.log, {a,b});
	tick();
	result limited;
	limited.error = "ERROR: HTTP Error 429: Too Many Requests";
	done.set_value(limited);
	tick();
	assert(!watch.archives.active() && watch.log.items[1].archive.access == "rate_limited");
	watch.archives.begin(watch.log, {a});
	tick();
	watch.log.remove({a});
	done.set_value(denied);
	tick();
	assert(watch.log.items.size() == 2 && watch.log.items.front().id == b);
	watch.archives.begin(watch.log, {b});
	tick();
	watch.shutdown();
	assert(running->stop && !watch.archives.active());
#ifdef _WIN32
	std::wstring self(32768, 0);
	self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
	bin.exe = std::filesystem::path(self).string();
	auto probe = run(req, req.args(bin, cfg), std::make_shared<control>());
	assert(probe.ok && !probe.saved && probe.file.empty() && probe.live.empty());
	assert(probe.archive_line == "LW_ARCHIVE:" + a + "|was_live|public");
	req.archive_id = b;
	auto restricted = run(req, req.args(bin, cfg), std::make_shared<control>());
	assert(!restricted.ok && error(restricted.error).access == "subscriber_only");
#endif
}
