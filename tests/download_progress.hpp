#pragma once

#include "../ytdlp-interface/download_progress.hpp"
#include <cassert>
#include <iostream>

inline void test_download_progress()
{
	using namespace download_progress;
	using namespace std::chrono;
	const auto t = steady_clock::now();
	const auto wall = std::time(nullptr);
	tracker job;
	display ui;
	auto feed = [&](std::string_view line) {
		return job.feed(line, [&](const display &v) {
			ui = v;
			assert(ui.value < 1000);
		}, t, wall);
	};
	auto shows = [&](const char *s) { return ui.caption.find(s) != std::string::npos; };
	const auto start = "YI31:M{\"format_id\":\"v\",\"duration\":600,\"live_status\":\"was_live\"}\t[]";
	const auto finish = "YI31:D{\"status\":\"finished\",\"downloaded_bytes\":1024}\tv";
	const auto stats = "frame= 13 fps=61 size=    256KiB time=00:02:30.00 bitrate=200kbits/s speed= 2.48x\r\n";
	assert(timestamp("123:10:00.52") > 443400 && timestamp("N/A") < 0 && timestamp("-00:00:01") < 0);
	assert(ff_bytes("1kB") == 1024 && ff_bytes("2MiB") == 2097152);
	assert(number("1.22e+03x", "x") == 1220);
	assert(!feed(stats));
	feed(finish); // subtitles have no active video yet
	feed(start);
	assert(!feed("  Duration: 05:00:00.00, start: 0.0000"));
	assert(feed(stats) && ui.value == 250 && ui.eta == "00:03:02");
	assert(shows("25.0%") && shows("2.48x") && shows("Finish ") && shows("256.0 KiB / ~1.00 MiB"));
	assert(shows(finish_time(wall, 182).c_str()));
	feed("frame= 900 Lsize=   1024kB time=00:10:00.50 speed= 2.5x");
	assert(ui.value == 999 && !job.verified(true, 1));
	feed(finish);
	assert(ui.status == "processing" && ui.eta == " " && !job.verified(true, 1));
	assert(!feed(stats));
	feed("YI31:Aone");
	assert(job.verified(true, 1) && !job.verified(false, 1) && !job.verified(true, 0));
	assert(!job.verified(true, 1, 2));

	feed("YI31:M{\"duration\":1200,\"section_start\":90,\"section_end\":190,\"format_id\":\"v\"}\t[]");
	assert(ui.value == 0);
	feed("size= 1024KiB time=00:00:10.00 bitrate=800kbits/s speed=2x");
	assert(ui.value == 100 && ui.eta == "00:00:45" && shows("~10.00 MiB"));
	feed(finish);
	feed("YI31:Atwo");
	assert(job.verified(true, 2, 2) && !job.verified(true, 1));
	job = tracker{300};
	feed("YI31:M{\"section_start\":100,\"format_id\":\"v\"}\t[]");
	feed(stats);
	assert(ui.value == 750);

	for(auto meta : {"YI31:M{\"is_live\":true,\"duration\":10}\t[]", "YI31:M{}\t[]"})
	{
		job = tracker{};
		feed(meta);
		job.feed(stats, [&](const display &d) { ui = d; }, t + seconds{65}, wall);
		assert(ui.caption == "Elapsed 00:01:05  |  256.0 KiB" && ui.value == 0 && ui.eta == " ");
	}

	const auto split = "YI31:M{\"format_id\":\"v+a\",\"duration\":600}\t"
		"[{\"format_id\":\"v\",\"filesize\":4096},{\"format_id\":\"a\",\"filesize_approx\":1024}]";
	job = tracker{};
	feed(split);
	feed("YI31:D{\"status\":\"downloading\",\"downloaded_bytes\":2048,\"total_bytes\":4096,\"speed\":1024}\tv");
	assert(ui.value == 400 && ui.eta == "00:00:03" && shows("1.00 KiB/s") && shows("2.00 KiB / ~5.00 KiB"));
	feed("YI31:D{\"status\":\"finished\",\"total_bytes\":4096}\tv");
	assert(ui.value == 800 && ui.status != "processing");
	feed("YI31:D{\"status\":\"downloading\",\"downloaded_bytes\":512,\"speed\":256}\ta");
	assert(ui.value == 900 && ui.eta == "00:00:02");
	feed("YI31:D{\"status\":\"finished\",\"total_bytes\":1024}\ta");
	assert(ui.status == "processing" && shows("5.00 KiB"));
	assert(!feed("[Merger] Merging formats") && !feed(stats) && ui.status == "processing");
	feed("YI31:Afile");
	assert(job.verified(true, 1));

	job = tracker{};
	feed(split);
	feed("[download] Destination: file.fv.webm");
	feed("frame= 600 Lsize= 4096KiB time=00:10:00.00 speed=10x");
	assert(ui.value == 500);
	feed("YI31:D{\"status\":\"finished\",\"total_bytes\":4194304}\tv");
	assert(ui.value == 500);
	feed("[download] Destination: file.fa.webm");
	feed("size= 256KiB time=00:05:00.00 speed=10x");
	assert(ui.value == 750 && ui.eta == "00:00:30");
	feed("YI31:D{\"status\":\"finished\",\"total_bytes\":524288}\ta");
	feed("YI31:Afile");
	assert(job.verified(true, 1));

	job = tracker{};
	feed(split);
	feed(stats);
	assert(ui.value == 250);
	feed("YI31:D{\"status\":\"finished\",\"total_bytes\":1024}\tv+a");
	feed("YI31:Afile");
	assert(job.verified(true, 1));

	job = tracker{};
	feed(start);
	feed("YI31:D{\"status\":\"downloading\",\"downloaded_bytes\":4096,\"total_bytes_estimate\":8192,\"speed\":2048}\tv");
	assert(ui.value == 500 && ui.eta == "00:00:02" && shows("2.00 KiB/s") && shows("Finish "));
	feed("YI31:D{\"status\":\"downloading\",\"downloaded_bytes\":4200,\"total_bytes_estimate\":10000}\tv");
	assert(ui.value == 500);
	feed("YI31:Afile");
	assert(!job.verified(true, 1)); // missing download completion
	job = tracker{};
	feed(start);
	feed(stats);
	feed("ERROR: ffmpeg exited with code 1");
	feed(finish);
	feed("YI31:Afile");
	assert(!job.verified(true, 1));
	job = tracker{};
	feed(start);
	feed("YI31:D{bad}\tv");
	feed(stats);
	feed("YI31:Afile");
	assert(!job.verified(true, 1));
	std::cout << "Download progress: FFmpeg, sections, native, split A/V, live and exit checks OK\n";
}
