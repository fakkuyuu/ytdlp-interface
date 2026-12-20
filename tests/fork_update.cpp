#include "queue_channel.hpp"
#include "youtube_ad.hpp"
#include "../ytdlp-interface/fork_update.hpp"
#include <cassert>
int main()
{
	using namespace fork_update;
	test_youtube_ad();
	test_queue_channel();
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
