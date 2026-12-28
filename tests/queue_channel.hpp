#pragma once
#include "../ytdlp-interface/queue_channel.hpp"
#include <cassert>

inline void test_queue_channel()
{
	using namespace queue_channel;
	assert(youtube_tab(L"https://www.youtube.com/@band/releases") == tab::media);
	assert(youtube_tab(L"https://www.youtube.com/@band/releases/?si=test#link") == tab::media);
	assert(youtube_tab(L"https://www.youtube.com/@band/streams") == tab::media);
	assert(youtube_tab(L"https://www.youtube.com/@band/playlists") == tab::other);
	assert(youtube_tab(L"https://www.youtube.com/@band?x=/releases") == tab::none);
	assert(youtube_tab(L"https://www.youtube.com/@releases") == tab::none);
	using nlohmann::json;
	const std::string video = "https://www.youtube.com/watch?v=video";
	const std::string id = "UC01234567890123456789_-";
	const std::string canonical = "https://www.youtube.com/channel/" + id;
	const std::string handle = "https://www.youtube.com/@投稿者";
	const json record {{"channel_id",id}, {"uploader_url",handle}};
	assert(resolve(record, true, video) == canonical);
	assert(resolve({{"channel_url",handle + "/videos?x=1"}}, true, video) == handle);
	assert(resolve({{"channel_url",nullptr}, {"uploader_url",handle}}, true, video) == handle);
	assert(resolve({{"uploader_id","@投稿者"}}, true, video) == handle);
	assert(resolve({}, true, "https://m.youtube.com/@投稿者/streams") == handle);
	assert(resolve({{"channel","Unknown"}, {"channel_url",5}}, true, video).empty());
	assert(resolve({{"channel_url","https://vimeo.com/author"}}, false, "") == "https://vimeo.com/author");
	for(const auto &bad : {"file:///test", "javascript:void(0)", "https:///oops", "https://www.youtube.com@invalid/channel/abc",
		"https://www.youtube.com/@abc\r\n", "https://www.youtube.com/@abc\\path"})
		assert(resolve({{"channel_url",bad}}, false, "").empty());
	assert(resolve({{"uploader_url","https://example.org/@other"}}, true, video).empty());
	assert(resolve({{"channel_url",video}}, true, video).empty());
	const json playlist {{"channel_url",handle}, {"entries",json::array({record})}};
	selection selected;
	selected.add(resolve(record, true, video));
	selected.add(resolve({{"channel_url",canonical}}, true, video));
	selected.add(resolve(playlist, true, "https://www.youtube.com/playlist?list=example"));
	selected.add(resolve({}, true, video));
	assert(selected.links.size() == 2 && selected.links[0] == canonical && selected.links[1] == handle);
	assert(selected.missing == 1);
}
