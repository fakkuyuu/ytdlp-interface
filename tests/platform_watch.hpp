#pragma once
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>
#include <deque>

inline void test_platform_watch()
{
	using namespace live_watch;
	using live_platform::site;
	const auto twitch = normalize("https://www.twitch.tv/Some_Channel/videos?x=1");
	const auto kick = normalize("https://kick.com/Moneinori");
	assert(twitch == "https://twitch.tv/some_channel");
	assert(kick == "https://kick.com/moneinori");
	assert(normalize("https://kick.com.evil.invalid/a").empty());
	assert(normalize("https://kick.com/video/abc").empty());
	assert(normalize("https://twitch.tv/videos/123").empty());
	assert(normalize("https://kick.com/name?foo=bar") == "https://kick.com/name");
	assert(normalize("@example") == "https://www.youtube.com/@example");
	const auto tk = live_platform::key(twitch, "123456");
	const auto kk = live_platform::key(kick, "01ABC-def");
	assert(tk == "twitch:some_channel:123456" && kk == "kick:moneinori:01ABC-def");
	assert(valid_stream_id(tk) && valid_stream_id(kk) && !valid_id(tk));
	assert(!valid_stream_id("kick:bad/slug:123") && !valid_stream_id("twitch:a:../x"));
	assert(video_url(tk) == twitch && video_url(kk) == kick);
	assert(live_platform::native_id(kk) == "01ABC-def");

	settings cfg;
	cfg.folder = "D:\\Live";
	assert(cfg.add(twitch) && cfg.add(kick) && cfg.add("@example"));
	cfg.custom = {true, true, "-f b --write-thumbnail"};
	cfg.site_custom[1] = live_arguments{true, true, "-f best --downloader ffmpeg"};
	auto restored = settings::decode(cfg.encode());
	assert(restored.custom == cfg.custom && restored.site_custom == cfg.site_custom);
	assert(restored.profile_for(kick) == cfg.custom);
	assert(restored.profile_for(twitch) == *cfg.site_custom[1]);
	tools bin{"yt-dlp.exe", "", "", "", "", false};
	auto has = [](const auto &args, const std::string &v) {
		return std::find(args.begin(), args.end(), v) != args.end();
	};
	request probe{kick};
	auto args = probe.args(bin, cfg);
	assert(args.back() == kick && has(args, "--simulate") && !has(args, "--write-thumbnail"));
	result live;
	live.ok = true;
	live.parse_entry(R"({"id":"01ABC-def","channel":"Moneinori","is_live":true})", kick);
	assert(live.live.size() == 1 && live.live[0].id == kk);
	request recording{kick, live.live[0], false, cfg.profile_for(kick)};
	args = recording.args(bin, cfg);
	assert(args.back() == kick && has(args, "--no-live-from-start") &&
		has(args, "live_status=is_live & id = '01ABC-def'") && has(args, "--write-thumbnail"));
	request twitch_record{twitch, {tk, "Test"}, false, cfg.profile_for(twitch)};
	args = twitch_record.args(bin, cfg);
	assert(args.back() == twitch && has(args, "--downloader") && !has(args, "--write-thumbnail"));
	recording_history history;
	history.begin({kk, "", "", "", "Recording", "", {}, kick});
	history.finish(kk, "Saved", "D:\\Live\\test.mkv");
	recording_history loaded;
	loaded.restore(history.encode());
	assert(!loaded.unreadable && loaded.items.size() == 1 && loaded.items[0].url() == kick && loaded.items[0].channel_url == kick);

	monitor m;
	m.cfg = cfg;
	std::vector<request> calls;
	std::deque<std::promise<result>> replies;
	auto tick = [&](int t) {
		m.tick(instant{} + seconds(t), "12:00", [&](const request &r, token) {
			calls.push_back(r);
			return replies.emplace_back().get_future();
		});
	};
	// Keep only the Kick channel active for deterministic scheduling.
	for(auto &c : m.cfg.channels) c.enabled = c.url == kick;
	tick(0);
	assert(calls.size() == 1 && calls[0].args(bin, cfg).back() == kick);
	replies[0].set_value(live);
	tick(1);
	assert(calls.size() == 2 && m.recordings(kick) == 1 && !calls[1].from_start);
	tick(60);
	replies.back().set_value(live);
	tick(61);
	assert(calls.size() == 3 && m.recordings(kick) == 1);
	result saved;
	saved.ok = saved.saved = true;
	saved.file_bytes = 100;
	replies[1].set_value(saved);
	tick(62);
	tick(120);
	result offline;
	offline.error = "ERROR: [Kick] The channel is not currently live";
	replies.back().set_value(offline);
	tick(121);
	assert(!m.rows.at(kick).error && !m.recordings() && m.seen(kk));
}
