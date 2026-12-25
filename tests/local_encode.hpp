#pragma once
#include "../ytdlp-interface/local_encode.hpp"
#include <cassert>
#include <fstream>
#include <iostream>

inline void test_local_encode()
{
	namespace le = local_encode;
	namespace disk = std::filesystem;
	const std::string custom = "[Encode] -f b --downloader ffmpeg --downloader-args \"ffmpeg_o:" +
		std::string(le::defaults) + "\" --write-info-json --write-subs -o ignored";
	assert(le::codec_options(custom) == live_watch::split_options(le::defaults));
	assert(le::codec_options("") == le::codec_options(custom));
	assert(le::supported("a.TS") && le::supported("a.WeBM") && !le::supported("fake.mp4.exe"));
	auto sw = le::codec_options("--downloader-args=\"ffmpeg_o:-c:v libx265 -crf 26\"");
	assert(sw == std::vector<std::string>({"-c:v","libx265","-crf","26","-c:a","copy"}));
	for(auto bad : {"-c:v copy", "-c:v libx264 -y", "-i test", "-c:v hevc_nvenc another.mp4",
		"-c:v hevc_amf -passlogfile file", "-c:v", "-c:v libx264 -f tee"})
	{
		bool rejected = false;
		try { le::codec_options(std::string("--downloader-args \"ffmpeg_o:") + bad + "\""); }
		catch(const std::invalid_argument &) { rejected = true; }
		assert(rejected);
	}
	auto root = disk::temp_directory_path() / ("encode-unit-" +
		std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	assert(disk::create_directory(root));
	auto input = root / u8"録画 #1 & test.mkv";
	std::ofstream(input) << "input";
	auto old = root / u8"録画 #1 & test.encoded.mp4";
	std::ofstream(old) << "original";
	disk::path temp;
	std::uintmax_t bytes = 0;
	{
		le::output file;
		temp = file.prepare(input, root);
		auto args = le::command("ffmpeg.exe", input, temp, custom);
		assert(std::count(args.begin(),args.end(),le::utf8(input)) == 1 && args.back() == le::utf8(temp));
		assert(std::find(args.begin(),args.end(),"--write-subs") == args.end());
		assert(std::find(args.begin(),args.end(),"-n") != args.end());
		std::ofstream(temp) << "partial";
		assert(file.publish(false,true,bytes).empty() && file.publish(true,false,bytes).empty());
	}
	assert(!disk::exists(temp) && !disk::exists(temp.parent_path()));
	{
		le::output a,b;
		auto x = a.prepare(input, root), y = b.prepare(input, root);
		assert(x != y);
		std::ofstream(x) << "complete";
		std::ofstream(y) << "second";
		assert(a.publish(true,true,bytes) == root / u8"録画 #1 & test.encoded (2).mp4" && bytes == 8);
		assert(b.publish(true,true,bytes) == root / u8"録画 #1 & test.encoded (3).mp4" && bytes == 6);
	}
	assert(disk::file_size(input)==5 && disk::file_size(old)==8);
	disk::remove_all(root);
	le::meter progress;
	download_progress::display view;
	auto feed = [&](std::string s) { progress.feed(s, [&](const auto &d) { view = d; }); };
	feed("  Duration: 01:00:00.00, start: 15.2200, bitrate: 4500 kb/s\r\n");
	feed("frame=3000");
	feed("total_size=44");
	feed("out_time=00:00:05.000000");
	feed("progress=continue");
	assert(view.caption.find("44 B / --") != std::string::npos);
	feed("total_size=104857600");
	feed("out_time=00:15:00.000000");
	feed("speed=2.50x");
	feed("progress=continue");
	assert(view.value==250 && view.eta=="00:18:00" && view.caption.find("~400.0 MiB")!=std::string::npos);
	assert(!progress.ended);
	feed("out_time=01:00:01.000000");
	feed("progress=end");
	assert(progress.ended && view.value==999);
	le::meter unknown;
	unknown.feed("progress=end", [&](const auto &d) { view=d; });
	assert(!unknown.ended && view.caption.starts_with("Elapsed") && view.value==0);
	std::cout << "Local encode: presets, duration, filenames, non-overwrite, cancellation and progress OK\n";
}
