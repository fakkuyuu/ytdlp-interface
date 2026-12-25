#pragma once
#include "../ytdlp-interface/queue_archive.hpp"
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>
#include <iostream>

inline void test_queue_archive()
{
	namespace qa = queue_archive;
	using namespace live_watch;
	using nlohmann::json;
	const std::string id = "abcdefghijk", other = "aaaaaaaaaaa";
	assert(qa::key("https://youtu.be/abcdefghijk?t=12") == id);
	assert(qa::key("https://www.youtube.com/shorts/abcdefghijk") == id);
	assert(qa::key("https://www.youtube.com/live/abcdefghijk?si=X") == id);
	assert(qa::key("https://www.youtube.com/watch?v=abcdefghijk&list=PL1").empty());
	assert(qa::key("https://youtube.com/@channel/live").empty());
	assert(qa::key("D:\\Videos\\test.mp4").empty());
	assert(qa::key("https://twitch.tv/videos/1234567890?t=5m") == "twitch:1234567890");
	assert(qa::key("https://twitch.tv/videos/123/other").empty());
	assert(qa::key("https://test.invalid/videos/123").empty());
	assert(archive_url("twitch:1234?other=1").empty());
	assert(qa::metadata(json{{"live_status","post_live"},{"availability","public"}}) == "post_live");
	assert(qa::metadata(json{{"live_status","was_live"},{"availability","private"}}) == "Private");
	assert(qa::metadata(json{{"live_status","was_live"},{"availability","subscriber_only"}}) == "Members only");
	assert(qa::metadata(json{{"is_live",true}}) == "Live");
	assert(qa::metadata(json{{"was_live",true}}) == "was_live");
	assert(qa::metadata(json{{"availability","unlisted"}}) == "Unlisted");
	assert(qa::metadata(json{{"live_status",nullptr}}) == "Unchecked");
	assert(qa::metadata(json{{"entries",json::array()}}) == "---");
	assert(qa::metadata(json{{"local_file",true}}) == "---");
	assert(qa::error("ERROR: Private video. Sign in.") == "Private");
	assert(qa::error("ERROR: Video was removed by the uploader") == "Removed");
	assert(qa::error("ERROR: You need access to this subscriber-only content") == "Members only");
	assert(qa::error("ERROR: This live event will begin in 2 hours") == "Upcoming");
	assert(qa::error("ERROR: Video unavailable") == "Unavailable");
	assert(qa::error("ERROR: timed out") == "Check failed");
	for(auto label : {"Private","Removed","Members only","Unlisted","was_live (unlisted)","post_live",
		"was_live","Upcoming","Live","Video","Public","Blocked","Unavailable","Check failed","Rate limited"})
		assert(qa::lookup(label) && qa::lookup(label)->label() == label);
	assert(!qa::lookup("Checking...") && !qa::lookup("unknown value"));
	assert(qa::lookup("Private")->tone() == archive_tone::hidden);
	assert(qa::lookup("post_live")->tone() == archive_tone::waiting);
	const std::vector<unsigned> old {0,1,9,2,10,3,5,6,7,8,4,11};
	auto migrated = qa::order(old);
	assert(migrated.size() == 13 && migrated.at(6) == 12 && qa::order(migrated) == migrated);
	migrated.erase(migrated.begin()+6);
	assert(migrated == old && qa::order({}).at(4) == 12);
	assert(qa::order({1,1,2,3,4,5,6,7,8,9,10,11}).at(0) == 0);

	archive_checks batch;
	const std::string twitch = "twitch:1234567890";
	batch.begin_queue({id, id, twitch, "bad", other});
	assert(batch.active());
	instant now {};
	std::vector<std::string> calls, labels;
	std::promise<result> reply;
	token running;
	auto tick = [&] {
		batch.advance(now, [&](const request &r, token state) {
			tools bin;
			bin.exe = "yt-dlp.exe";
			auto args = r.args(bin, {});
			assert(args.back() == (r.archive_id == twitch ? "https://www.twitch.tv/videos/1234567890" : video_url(r.archive_id)));
			for(auto s : {"--simulate","--skip-download","--no-playlist"})
				assert(std::find(args.begin(),args.end(),s) != args.end());
			calls.push_back(r.archive_id);
			running = state;
			reply = {};
			return reply.get_future();
		}, "2026-01-01 12:00", [&](const auto &key) { return key != other; },
			[&](const auto &, archive_info v) { labels.push_back(v.label()); });
	};
	tick();
	assert(batch.current_id() == id);
	result done;
	done.ok = true;
	done.archive_line = "LW_ARCHIVE:abcdefghijk|post_live|public";
	reply.set_value(done);
	tick();
	assert(labels.size() == 1 && labels.back() == "post_live" && calls.size() == 1);
	now += seconds(2);
	tick();
	assert(batch.current_id() == twitch);
	done.archive_line = "LW_ARCHIVE:v1234567890|was_live|public";
	reply.set_value(done);
	tick();
	now += seconds(2);
	tick();
	assert(!batch.active() && calls.size() == 2 && labels.back() == "was_live");
	batch.begin_queue({id,twitch});
	tick();
	batch.stop();
	assert(running->stop);
	reply.set_value(done);
	tick();
	assert(!batch.active() && labels.size() == 2);
	std::cout << "Queue archive: metadata, labels, column migration, no-download YouTube/Twitch checks, deduplication and cancellation OK\n";
}
