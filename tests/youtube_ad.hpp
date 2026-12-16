#pragma once
#include "../ytdlp-interface/youtube_ad.hpp"
#include <cassert>

inline void test_youtube_ad()
{
	using namespace youtube_ad;
	const std::wstring target = L"https://www.youtube.com/watch?v=Ad-01_abC23";
	auto check = [&](std::wstring data, result expected) {
		const auto original = data;
		const auto status = prepare(data);
		assert(status == expected);
		if(status == result::found) assert(data == target);
		else if(status == result::plain) assert(data == original);
		else assert(data.empty());
	};
	for(auto key : {L"addocid",L"ad_docid",L"addebug_videoId",L"ad_debug_videoId"})
		check(std::wstring{L"\ufeff {\r\n \"docid\":\"Main_012345\", \""} + key +
			L"\" : \"Ad-01_abC23\",\r\n \"name\":\"日本🛒\", \"s\":\"https://example.org/?secret\" }", result::found);
	check(LR"({"addocid":"Ad-01_abC23","addebug_videoId":"Ad-01_abC23"})", result::found);
	check(LR"({"addocid":"","addebug_videoId":"Ad-01_abC23"})", result::found);
	check(LR"({"addocid":"empty_video","addebug_videoId":"empty_video","docid":"Main_012345"})", result::missing);
	check(LR"({"addocid":"empty_video","addebug_videoId":"Ad-01_abC23"})", result::found);
	check(LR"({"docid":"Main_012345","videoId":"Main_012345","url":"https://example.org"})", result::missing);
	check(LR"({"addocid":"Ad-01_abC23","ad_docid":"Main_012345"})", result::ambiguous);
	check(LR"({"addocid":"Ad-01_abC23","addocid":"Main_012345"})", result::ambiguous);
	check(LR"({"other":{"addocid":"Ad-01_abC23"}})", result::missing);
	check(LR"({"addocid":"bad&list=xy"})", result::invalid);
	check(LR"({"addocid":"Ad-01_abC23")", result::invalid);
	check(LR"({"addocid":"Ad-01_abC23"} https://example.org)", result::invalid);
	check(LR"({"addocid":12345678901})", result::invalid);
	check(LR"({"addocid":"Ad-01_abC2"})", result::invalid);
	check(LR"({"addocid":"Ad-01_abC234"})", result::invalid);
	check(L"{" + std::wstring(1024*1024,L'x'), result::invalid);
	check(L"{" + std::wstring(L"\"nested\":") + std::wstring(10000,L'['), result::invalid);
	check(L"https://www.youtube.com/watch?app=desktop&v=Ad-01_abC23&list=test", result::plain);
	check(L"https://youtu.be/a\r\nhttps://youtu.be/b", result::plain);
	check(L"https://example.org\n{\"addocid\":\"Ad-01_abC23\"}", result::invalid);
	check(L"", result::plain);
}
