#pragma once
#include "../ytdlp-interface/ytdlp_release.hpp"
#include "../ytdlp-interface/queue_download.hpp"
#include <cassert>

inline void test_release_checks()
{
	using namespace std::chrono;
	nlohmann::json release {{"published_at", "2026-12-16T00:05:00Z"}};
	for(const auto *tag : {"2026.12.15", "2026.12.15.235959", "v2026.12.15"})
	{
		release["tag_name"] = tag;
		assert(ytdlp_release::date(release) == year(2026)/12/15);
	}
	for(const auto *bad : {"", "2026.02.29", "2026.0x.15", "latest"})
	{
		release["tag_name"] = bad;
		assert(ytdlp_release::date(release) == year(2026)/12/16);
	}
	release["tag_name"] = nullptr;
	assert(ytdlp_release::date(release) == year(2026)/12/16);
	release["published_at"] = "bad";
	assert(!ytdlp_release::date(release));

	queue_download::slot slot;
	assert(!slot.release(true, false, true));  // channel or playlist
	assert(!slot.release(true, true, false));  // started on add
	assert(!slot.release(false, false, false));
	assert(!slot.released);
	assert(slot.release(true, false, false));
	assert(!slot.release(true, false, false));  // repeated notification
}
