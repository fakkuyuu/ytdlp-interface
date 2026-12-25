#pragma once
#ifdef _WIN32
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>

// The CI runner can exercise the real queue without a GPU, network or FFmpeg.
// Fail if a second local worker starts while the first one is still writing.
inline int local_encoder_fixture(int argc, char **argv)
{
	namespace fs = std::filesystem;
	std::vector<std::string_view> args(argv+1, argv+argc);
	auto has = [&](std::string_view v) { return std::find(args.begin(), args.end(), v) != args.end(); };
	if(!has("-n") || !has("-i") || !has("pipe:1") || !has("hevc_qsv") || !has("hvc1")) return 13;
	const auto target = fs::path(args.back());
	// Only write a test file in a staging directory in our CI fixture.
	if(!GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0) || target.filename() != "video.mp4" ||
		!target.parent_path().filename().string().starts_with(".ytdlp-encode-")) return 14;
	if(!fs::create_directory("encoding.busy")) return 15;
	std::cerr << "  Duration: 00:00:10.00, start: 0.0\n";
	std::cout << "frame=100\ntotal_size=4096\nout_time=00:00:05.000000\nspeed=2.0x\nprogress=continue" << std::endl;
	Sleep(650);
	std::ofstream(target) << "encoded";
	std::cout << "frame=200\nout_time=00:00:10.000000\nprogress=end" << std::endl;
	fs::remove("encoding.busy");
	return 0;
}
#endif
