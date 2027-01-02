#include "queue_channel.hpp"
#include "youtube_ad.hpp"
#include "../ytdlp-interface/fork_update.hpp"
#include <cassert>
#include "live_watch.hpp"
#include "live_archive.hpp"
#include "format_selection.hpp"
#include <iostream>
#include "live_diagnostics.hpp"
#include "exit_confirmation.hpp"
#include "live_fallback.hpp"
#include "download_progress.hpp"
#include "local_encode.hpp"
#include "queue_archive.hpp"
#include "output_view.hpp"
#include "local_encoder_fixture.hpp"
#include "release_checks.hpp"
#include "../ytdlp-interface/queue_download.hpp"
int main(int argc, char **argv)
{
#ifdef _WIN32
	if(argc > 1 && std::string_view(argv[1]) == "-version") return 0;
	if(argc > 1 && std::string_view(argv[1]) == "-hide_banner")
		return local_encoder_fixture(argc, argv);
#endif
	// On Windows the same test executable acts as a deterministic yt-dlp child.
	if(argc > 1 && std::string_view(argv[1]) == "--version")
	{
		std::cout << "2026.01.01" << std::endl;
		return 0;
	}
	if(argc > 1 && std::string_view(argv[1]) == "--ignore-config")
	{
		const std::vector<std::string_view> received(argv + 2, argv + argc);
		auto has = [&](std::string_view s) {
			return std::find(received.begin(), received.end(), s) != received.end();
		};
		if(received.back() == "https://www.youtube.com/@probe29/streams")
		{
			if(!has("--flat-playlist")) return 16;
			std::cerr << "ERROR: [youtube:tab] @probe29: This channel does not have a streams tab" << std::endl;
			return 1;
		}
		if(received.back() == "https://www.youtube.com/@probe29/live")
		{
			if(!has("--simulate") || !has("--skip-download") || !has("--no-playlist") ||
				!has("%(.{id,title,channel,uploader,live_status,is_live})j") || has("--flat-playlist") ||
				has("--write-thumbnail") || has("--live-from-start") || !has("firefox")) return 17;
			std::cout << R"({"id":"t0000000029","title":"Live","live_status":"is_live"})" << std::endl;
			return 0;
		}
		if(received.back() == "https://www.youtube.com/watch?v=zzzzzzzzz27")
		{
			if(has("--no-warnings") || !has("--live-from-start")) return 15;
			// Use our own existing executable only to check file presence and size.
			std::cout << "LW_OPEN:zzzzzzzzz27" << std::endl;
			std::cerr << "ERROR: Did not get any data blocks" << std::endl;
			std::cerr << "WARNING: [youtube] zzzzzzzzz27: Video is no longer live" << std::endl;
			std::cout << "LW_FILE:" << nlohmann::json(std::string(argv[0])).dump() << std::endl;
			std::cout << "LW_SAVED:zzzzzzzzz27" << std::endl;
			return 1;
		}
		if(has("LW_ARCHIVE:%(id)s|%(live_status)s|%(availability)s"))
		{
			if(!has("--simulate") || !has("--skip-download") || !has("--no-playlist") ||
				has("--write-comments") || has("--live-from-start") || has("--no-simulate")) return 14;
			if(received.back() == "https://www.youtube.com/watch?v=aaaaaaaaaaa")
			{
				std::cout << "LW_ARCHIVE:aaaaaaaaaaa|was_live|public" << std::endl;
				return 0;
			}
			std::cerr << "ERROR: Join this channel to get access to members-only content" << std::endl;
			return 1;
		}
		const bool scan = has("--dump-json");
		if(has("after_move:LW_FILE:%(filepath)j") == scan) return 12;
		if(has("--sleep-interval") || has("--max-sleep-interval") || has("[fixture]")) return 10;
		for(auto option : {"--write-subs", "en,ja,live_chat", "bv[height<=720]+ba/b", "Test path/%(title)s.%(ext)s"})
			if(has(option) == scan) return 11;
		for(int i = 2; i < argc; ++i)
		{
			const std::string_view token = argv[i];
			if(token == "--dump-json")
			{
				std::cout << R"({"id":"0123456789_","live_status":"is_live"})" << std::endl;
				return 0;
			}
			if(token == "--live-from-start")
			{
				std::cerr << "ERROR: from start unavailable" << std::endl;
				return 1;
			}
			if(token == "--no-live-from-start")
			{
				std::cout << R"test(LW_CHANNEL:"Test channel"
LW_TITLE:"A test stream"
LW_FILE:"D:\\Custom path\\test.mkv"
)test";
				std::cout << "LW_OPEN:0123456789_\nLW_BYTES:12345\nLW_SAVED:0123456789_" << std::endl;
				return 0;
			}
		}
		return 2;
	}
	test_download_progress();
	test_local_encode();
	test_queue_archive();
	test_output_view();
	test_live_fallback();
	test_exit_confirmation();
	test_recording_diagnostics();
	test_live_archive();
	test_format_preview();
	test_live_watch();
	using namespace fork_update;
	test_youtube_ad();
	test_queue_channel();
	test_release_checks();
	{
		queue_download::stop_state stop;
		assert(!stop.requested());
		assert(stop.request());
		assert(stop.requested());
		assert(!stop.request());
		stop.reset();
		assert(!stop.requested());
		assert(stop.request());
	}
	using nlohmann::json;
	assert(!revision_of("v2.21.0") && !revision_of("v2.21.0-r13a") && !revision_of("v2.21.0-r65536"));
	assert(revision_of("v2.21.0-r15") == 15);
	assert(!revision_of("v2.22.0-r1/../asset"));
	auto release = [](std::string tag) {
		return json{{"tag_name",tag},{"draft",false},{"prerelease",false},{"published_at","2026-12-15T00:00:00Z"},
			{"assets",json::array({json{{"name","ytdlp-interface.7z"},{"size",50000},{"browser_download_url",url(tag)}}})}};
	};
	auto a = release("v2.21.0-r14"), b = release("v2.21.0-r15");
	assert(valid(a));
	assert(published(json::array()).empty());
	assert(published(json::array({a,b})).front()["tag_name"] == "v2.21.0-r15");
	for(auto key : {"prerelease","draft"}) {
		auto bad = a;
		bad[key] = true;
		assert(!valid(bad));
	}
	assert(!valid(release("v2.22.0")));
	a["assets"][0]["browser_download_url"] = "https://example.com/ytdlp-interface.7z";
	assert(!valid(a));
	b["assets"].clear();
	assert(published(json::array({nullptr, a,b})).empty());
}
