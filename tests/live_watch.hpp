#pragma once
#include "../ytdlp-interface/live_watch.hpp"
#include <cassert>
#include <iostream>
#include <fstream>
#include "live_arguments_fixture.hpp"
#include "live_drop.hpp"
#ifdef _WIN32
#include "../ytdlp-interface/live_win.hpp"
#endif

inline void test_live_history()
{
	using namespace live_watch;
	const std::string id = "0123456789_";
	const std::string link = "https://www.youtube.com/watch?v=" + id;
	assert(queue_video_id(link + "&t=30") == id && video_url(id) == link);
	assert(queue_video_id("https://youtu.be/" + id + "?t=60") == id);
	assert(queue_video_id("https://youtube.com/live/" + id) == id);
	assert(queue_video_id(link + "&list=PL123").empty());
	assert(queue_video_id("https://example.org/watch?v=" + id).empty());
	assert(video_url("../bad").empty());
	recording_history book;
	book.import_ids(json::array({id,id,"invalid",nullptr}));
	assert(book.items.size() == 1 && book.items[0].url() == link && book.items[0].started.empty());
	book.begin({"aaaaaaaaaaa","2026-01-01 01:01","テスト","タイトル","Recording","D:\\Live",{}});
	book.begin({"bbbbbbbbbbb","2026-01-01 01:02","Test","Title","Recording","D:\\Live",{}});
	book.finish("bbbbbbbbbbb", "Failed");
	book.remove({id,"aaaaaaaaaaa","bbbbbbbbbbb"});
	assert(book.items.size() == 1 && book.items.front().active());
	recording_history restored;
	restored.restore(book.encode());
	assert(!restored.unreadable && restored.items.size() == 1 && restored.items[0].status == "Interrupted");
	restored.begin(book.items.front());
	assert(restored.items.size() == 1 && restored.items.front().active());
	restored.finish("aaaaaaaaaaa","Saved","D:\\Live\\日本語\\test.mkv");
	recording_history again;
	again.restore(restored.encode());
	assert(again.encode() == restored.encode() && !again.unreadable);
	again.remove({"aaaaaaaaaaa"});
	assert(again.encode().empty() && again.dirty);
	again.restore(json::array({json{{"id","invalid"}}}));
	assert(again.unreadable);

	result output;
	output.parse_output(R"json(LW_FILE:"D:\\Live\\日本語\\my file.mkv")json");
	output.parse_output("LW_FILE:bad json");
	output.parse_output(R"json(LW_CHANNEL:"テスト")json");
	output.parse_output(R"json(LW_TITLE:"A \"quoted\" name")json");
	assert(output.file == "D:\\Live\\日本語\\my file.mkv");
	assert(output.channel_name == "テスト" && output.recorded_title == "A \"quoted\" name");
	output.file = "tests/live_watch.hpp";
	output.inspect_file();
	assert(output.file_bytes > 0);
	output.file = "tests/does-not-exist.mkv";
	output.inspect_file();
	assert(output.file_bytes == 0);

	// A user STOP may bypass yt-dlp's normal final rename. Recover the
	// aggregate chat JSONL written before interruption as a partial sidecar.
	auto partial_path = std::filesystem::temp_directory_path() / "ytdlp-interface-live-chat-stop-test.live_chat.json";
	auto partial_temp = partial_path;
	partial_temp += ".part";
	auto partial_fragment = partial_path;
	partial_fragment += ".part-Frag14";
	auto partial_index = partial_path;
	partial_index += ".ytdl";
	std::error_code cleanup_error;
	for(const auto &path : {partial_path, partial_temp, partial_fragment, partial_index})
	{
		cleanup_error.clear();
		std::filesystem::remove(path, cleanup_error);
	}
	{
		std::ofstream partial_stream(partial_temp, std::ios::binary);
		assert(partial_stream);
		partial_stream << R"json({"partial":true})json" << '\n';
	}
	{
		std::ofstream fragment_stream(partial_fragment, std::ios::binary);
		assert(fragment_stream);
		fragment_stream << "raw fragment";
	}
	{
		std::ofstream index_stream(partial_index, std::ios::binary);
		assert(index_stream);
		index_stream << "{}";
	}
	const auto partial_utf8 = partial_path.u8string();
	result recovered;
	recovered.file.assign(reinterpret_cast<const char *>(partial_utf8.data()), partial_utf8.size());
	recovered.inspect_file(true);
	if(!recovered.partial_file || recovered.file_bytes == 0)
	{
		std::error_code debug_error;
		std::cerr << "chat recovery diagnostic: partial_file=" << recovered.partial_file
			<< " bytes=" << recovered.file_bytes
			<< " file=" << recovered.file
			<< " final_exists=" << std::filesystem::exists(partial_path, debug_error)
			<< " part_exists=" << std::filesystem::exists(partial_temp, debug_error)
			<< " part_regular=" << std::filesystem::is_regular_file(partial_temp, debug_error);
		debug_error.clear();
		if(std::filesystem::exists(partial_temp, debug_error))
		{
			debug_error.clear();
			std::cerr << " part_size=" << std::filesystem::file_size(partial_temp, debug_error);
		}
		std::cerr << std::endl;
	}
	assert(recovered.partial_file && recovered.file_bytes > 0);
	assert(std::filesystem::is_regular_file(partial_path));
	assert(!std::filesystem::exists(partial_temp));
	assert(std::filesystem::exists(partial_fragment));
	assert(std::filesystem::exists(partial_index));
	std::filesystem::remove(partial_path, cleanup_error);
	std::filesystem::remove(partial_fragment, cleanup_error);
	std::filesystem::remove(partial_index, cleanup_error);

	// Normal yt-dlp finalization must also clean leftover raw fragments.
	{
		std::ofstream final_stream(partial_path, std::ios::binary);
		assert(final_stream);
		final_stream << R"json({"complete":true})json" << '\n';
	}
	{
		std::ofstream fragment_stream(partial_fragment, std::ios::binary);
		assert(fragment_stream);
		fragment_stream << "orphan fragment";
	}
	{
		std::ofstream index_stream(partial_index, std::ios::binary);
		assert(index_stream);
		index_stream << "{}";
	}
	result completed;
	completed.file.assign(reinterpret_cast<const char *>(partial_utf8.data()), partial_utf8.size());
	completed.inspect_file(true, true);
	assert(!completed.partial_file && completed.file_bytes > 0);
	assert(!std::filesystem::exists(partial_fragment));
	assert(!std::filesystem::exists(partial_index));
	std::filesystem::remove(partial_path, cleanup_error);

	// Without a finalized aggregate, raw fragments are valuable and must remain.
	{
		std::ofstream fragment_stream(partial_fragment, std::ios::binary);
		assert(fragment_stream);
		fragment_stream << "only remaining data";
	}
	{
		std::ofstream index_stream(partial_index, std::ios::binary);
		assert(index_stream);
		index_stream << "{}";
	}
	result unavailable;
	unavailable.file.assign(reinterpret_cast<const char *>(partial_utf8.data()), partial_utf8.size());
	unavailable.inspect_file(true);
	assert(std::filesystem::exists(partial_fragment));
	assert(std::filesystem::exists(partial_index));
	std::filesystem::remove(partial_fragment, cleanup_error);
	std::filesystem::remove(partial_index, cleanup_error);

	auto legacy = restored.encode();
	legacy.at(0).erase("channel_url");
	legacy.at(0).erase("note");
	again.restore(legacy);
	assert(!again.unreadable && again.items.front().channel_url.empty());
	legacy.at(0)["channel_url"] = "file:///not-a-channel";
	again.restore(legacy);
	assert(!again.unreadable && again.items.front().channel_url.empty());
}

inline void test_watch_results()
{
	using namespace live_watch;
	auto simulate = [](bool fail_first, bool opened, bool ok, bool marker, uintmax_t size, std::string expected) {
		monitor m;
		m.cfg.add("@test");
		const auto url = m.cfg.channels.front().url;
		const std::string id = "a0123456789";
		const auto link = video_url(id);
		std::promise<result> reply;
		token state;
		auto tick = [&](int t) {
			m.tick(instant{} + seconds(t), "13:28:00", [&](const request &, token s) {
				state = s;
				reply = std::promise<result>{};
				return reply.get_future();
			});
		};
		tick(0);
		assert(m.video_link(url).empty());
		result page;
		page.ok = true;
		page.live.push_back({id, "Live"});
		reply.set_value(page);
		tick(1);
		assert(m.video_link(url) == link);
		if(fail_first)
		{
			result failed;
			failed.error = "test diagnostic";
			state->opened = true;
			reply.set_value(failed);
			tick(2);
			assert(m.video_link(url) == link && m.activity(url).find("(retry)") != std::string::npos);
		}
		result final;
		final.ok = ok;
		final.saved = marker;
		final.file_bytes = size;
		state->opened = opened;
		reply.set_value(final);
		tick(3);
		assert(!m.recordings() && m.video_link(url) == link && m.video_link(normalize("@other")).empty());
		assert(m.rows[url].detail.starts_with(expected) && m.log.items.front().status == expected);
		assert(m.seen(id) == marker && !m.log.items.front().note.empty());
		if(fail_first)
		{
			assert(m.rows[url].detail.find("test diagnostic") != std::string::npos);
			assert(m.log.items[0].diagnostic.find("Retry: From live edge") != std::string::npos);
		}
		assert(m.log.encode().dump().find("test diagnostic") == std::string::npos);
		monitor restored;
		restored.log.restore(m.log.encode());
		assert(restored.video_link(url) == link && restored.log.encode() == m.log.encode());
	};
	simulate(true, false, true, false, 0, "Unverified");
	simulate(false, false, true, false, 0, "Not started");
	simulate(false, true, true, false, 0, "Unverified");
	simulate(false, true, true, true, 0, "Unverified");
	simulate(false, true, true, true, 50000, "Saved");
	simulate(true, true, true, true, 4200000, "Saved (retry)");
	simulate(true, false, false, false, 0, "Failed");
	simulate(false, true, false, true, 20000, "File + error");
}

inline void test_live_watch()
{
	using namespace live_watch;
	test_live_history();
	test_live_drop();
	test_watch_results();
	settings cfg;
	assert(cfg.interval == 60 && cfg.from_start && !cfg.scan_cookies);
	cfg.folder = "C:\\Live test\\録画";
	assert(cfg.add(" @名前 "));
	assert(!cfg.add("https://www.youtube.com/@名前/streams?x=1"));
	assert(!cfg.add("https://www.youtube.com.evil.invalid/@x"));
	assert(!cfg.add("https://www.youtube.com/watch?v=abcdefghijk"));
	assert(!cfg.add("--exec not-a-command"));
	assert(!cfg.add("https://www.youtube.com/@a\n--help"));
	assert(settings::decode(cfg.encode()).encode() == cfg.encode());
	assert(!interval_value("1") && !interval_value("60s") && interval_value("20") == 20);
	result page;
	page.ok = true;
	for(auto status : {"was_live", "is_upcoming", "not_live", "post_live"})
		page.parse_entry(json{{"id","0123456789a"},{"live_status",status},{"is_live",true}}.dump());
	page.parse_entry("}{");
	page.parse_entry(R"({"id":"--exec","live_status":"is_live"})");
	page.parse_entry(R"({"id":"0123456789_","channel":"Test","title":"配信","live_status":"is_live"})");
	assert(page.live.size() == 1 && page.live.front().title == "配信" && page.channel_name == "Test");

	tools bin {"yt-dlp.exe", "C:\\ffmpeg", "", "firefox", ""};
	auto url = cfg.channels.front().url;
	auto has = [](const auto &args, auto s) { return std::find(args.begin(), args.end(), s) != args.end(); };
	constexpr auto named_output = "%(channel,uploader|Channel).48s [%(channel_id,uploader_id,id)s]/%(title).120B [%(id)s] %(epoch)s.%(ext)s";
	request probe {url, {}, false};
	auto args = probe.args(bin, cfg);
	assert(args.back() == url + "/streams" && has(args,"--flat-playlist") && !has(args,"--cookies-from-browser"));
	assert(!has(args, "--output") && !has(args, named_output));
	request record {url, page.live.front(), true};
	args = record.args(bin, cfg);
	assert(has(args, "--live-from-start") && has(args, "live_status=is_live") && has(args, "firefox"));
	assert(args.back() == "https://www.youtube.com/watch?v=0123456789_");
	assert(has(args, named_output) && has(args, cfg.folder));
	request chat;
	chat.url = "https://www.youtube.com/watch?v=0123456789_";
	chat.video = page.live.front();
	chat.chat_job = true;
	chat.chat_folder = "D:\\Live Chat";
	chat.chat_output = "%(title)s.%(ext)s";
	auto chat_args = chat.args(bin, cfg);
	assert(has(chat_args, "--skip-download") && has(chat_args, "--write-subs"));
	assert(has(chat_args, "--sub-langs") && has(chat_args, "live_chat") && has(chat_args, "--no-overwrites"));
	assert(has(chat_args, chat.chat_folder) && has(chat_args, chat.chat_output));
	assert(chat_args.back() == chat.url && !has(chat_args, "--live-from-start"));
	result chat_output;
	chat_output.parse_output("[download] Destination: D:\\Live Chat\\title.live_chat.json");
	assert(chat_output.file == "D:\\Live Chat\\title.live_chat.json");
	chat_output.parse_output("[info] Writing video subtitles to: D:\\Live Chat\\subtitle.live_chat.json");
	assert(chat_output.file == "D:\\Live Chat\\subtitle.live_chat.json");
	auto from_now = record;
	from_now.from_start = false;
	assert(has(from_now.args(bin, cfg), named_output));

	{
		auto legacy = cfg.encode();
		legacy.erase("custom");
		auto custom = settings::decode(legacy);
		assert(!custom.custom.enabled && custom.custom.skip_sleep);
		assert(record.args(bin, custom) == args);
		custom.custom = {true, true, live_test_options};
		auto restored = settings::decode(custom.encode());
		assert(restored.custom == custom.custom);
		assert(probe.args(bin, restored) == probe.args(bin, cfg));
		auto rec = record.args(bin, restored);
		assert(has(rec, "bv[height<=720]+ba/b") && has(rec, "--write-subs"));
		assert(has(rec, "Test path/%(title)s.%(ext)s") && !has(rec, "[fixture]"));
		assert(std::find(rec.begin(), rec.end(), named_output) < std::find(rec.begin(), rec.end(), "-o"));
		assert(!has(rec, "15") && !has(rec, "--max-sleep-interval") && !has(rec, "60"));
		assert(rec.back() == args.back());
		custom.custom.skip_sleep = false;
		rec = record.args(bin, custom);
		assert(has(rec, "--sleep-interval") && has(rec,"15") && has(rec,"60"));
		custom.custom.enabled = false;
		assert(record.args(bin, custom) == args);
		custom.custom = {true, true,
			R"args([録画] --cookies "C:\Test path\cookies.txt" --min-sleep-interval=12 --sleep-requests 2 --sleep-subtitles 3 -t sleep --preset-alias=sleep --live-from-start --no-live-from-start -o "D:\録画 1\%(title)s.%(ext)s")args"};
		auto retry = record;
		retry.from_start = false;
		rec = retry.args(bin, custom);
		assert(!has(rec, "firefox") && has(rec, "C:\\Test path\\cookies.txt"));
		assert(has(rec, "D:\\録画 1\\%(title)s.%(ext)s") && custom.custom.options().size() == 4);
		assert(!has(rec,"--live-from-start") && has(rec,"--no-live-from-start"));
		assert(!has(record.args(bin,custom),"--no-live-from-start"));
		custom.custom.text = R"args(--match-filter "height <= 720" --match-filters=duration>5)args";
		rec = record.args(bin, custom);
		assert(has(rec,"live_status=is_live & height <= 720") && has(rec,"live_status=is_live & duration>5"));
		assert(!has(rec,"live_status=is_live"));
		const auto quoted = split_options(R"args(-o "a \"quoted\" path\\" --proxy "")args");
		const std::vector<std::string> expected {"-o", "a \"quoted\" path\\", "--proxy", ""};
		assert(quoted == expected);
		for(auto bad : {"[empty]", "-f \"best", "--simulate", "--skip-download", "--sleep-requests", "--", "--match-filters"})
		{
			custom.custom.text = bad;
			bool rejected = false;
			try { (void)custom.custom.options(); }
			catch(const std::invalid_argument &) { rejected = true; }
			assert(rejected);
		}
	}
	chat_manager chats;
	std::promise<result> chat_reply;
	assert(chats.start(chat, [&](const request &, token) { return chat_reply.get_future(); }));
	assert(chats.active(chat.video.id) && chats.tick().empty());
	result chat_finished;
	chat_finished.file = "D:\\Live Chat\\title.live_chat.json";
	chat_finished.file_bytes = 321;
	chat_finished.error = "Stopped";
	chat_reply.set_value(chat_finished);
	auto chat_completions = chats.tick();
	assert(chat_completions.size() == 1 && chat_completions.front().id == chat.video.id);
	assert(chat_completions.front().url == chat.url && chat_completions.front().output.file_bytes == 321);
	assert(!chats.active(chat.video.id));
	monitor m;
	cfg.add("@other");
	cfg.custom = {true, true, live_test_options};
	m.apply(cfg);
	std::vector<std::shared_ptr<std::promise<result>>> replies;
	std::vector<request> starts;
	std::vector<token> tokens;
	auto launch = [&](const request &r, token t) {
		starts.push_back(r);
		tokens.push_back(t);
		replies.push_back(std::make_shared<std::promise<result>>());
		return replies.back()->get_future();
	};
	auto tick = [&](int t) { m.tick(instant{} + seconds(t), "10:00:00", launch); };
	tick(0);
	assert(starts.size() == 2 && starts[0].scan() && starts[1].scan() && !m.recordings());
	replies[0]->set_value(page);
	replies[1]->set_value(page);
	tick(1);
	assert(starts.size() == 3 && m.recordings() == 1 && starts[2].from_start);
	assert(has(starts[2].args(bin, cfg), "--write-subs"));
	assert(has(starts[2].args(bin, cfg), "after_move:LW_FILE:%(filepath)j"));
	assert(m.log.items.size() == 1 && m.log.items.front().active() && m.log.items.front().title == "配信");
	assert(m.log.items.front().channel == "Test" && m.log.items.front().folder == cfg.folder);
	cfg.custom.text = "--write-thumbnail";
	m.apply(cfg);
	result failed;
	failed.error = "DVR unavailable";
	replies[2]->set_value(failed);
	tick(2);
	assert(starts.size() == 4 && !starts[3].from_start && !starts[3].scan());
	assert(has(starts[3].args(bin, cfg), "--write-subs") && !has(starts[3].args(bin, cfg), "--write-thumbnail"));
	assert(m.log.items.size() == 1 && m.log.items.front().active());
	tokens[3]->opened = true;
	assert(m.activity(url).starts_with("REC from now"));
	tick(59);
	assert(starts.size() == 4);
	tick(60);
	assert(starts.size() == 6);
	replies[4]->set_value(page);
	replies[5]->set_value(failed);
	tick(61);
	assert(starts.size() == 6 && m.recordings() == 1);
	result done;
	done.ok = done.saved = true;
	done.file = "D:\\custom\\test.mkv";
	done.file_bytes = 1234567;
	replies[3]->set_value(done);
	tick(62);
	assert(m.recordings() == 0 && m.dirty);
	assert(m.log.items.size() == 1 && m.log.items[0].file == done.file && m.log.items[0].status == "Saved (retry)");
	m.log.remove({page.live.front().id});
	assert(m.log.items.empty() && m.seen(page.live.front().id));
	monitor restored;
	restored.restore_saved(m.history());
	assert(restored.seen(page.live.front().id));
	tick(120);
	replies[6]->set_value(page);
	page.live.front().id = "zzzzzzzzzzz";
	replies[7]->set_value(page);
	tick(121);
	assert(starts.size() == 9 && starts[8].video.id == "zzzzzzzzzzz");
	assert(has(starts[8].args(bin, cfg), "--write-thumbnail"));
	cfg.channels[1].enabled = false;
	m.apply(cfg);
	assert(tokens[8]->stop);
	replies[8]->set_value(failed);
	tick(122);
	assert(m.log.items.size() == 1 && m.log.items.front().status == "Stopped");
	assert(m.recordings() == 0 && starts.size() == 9);
	tick(180);
	assert(starts.size() == 10 && starts.back().scan());
	m.shutdown();
	assert(tokens.back()->stop);
#ifdef _WIN32
	std::wstring path(32768, 0);
	path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
	bin.exe = std::filesystem::path(path).string();
	cfg.custom = {true, true, live_test_options};
	auto state = std::make_shared<control>();
	auto scan_result = run(probe, probe.args(bin,cfg), state);
	assert(scan_result.ok && scan_result.live.size() == 1);
	auto first = run(record, record.args(bin,cfg), state);
	assert(!first.ok && first.error.starts_with("ERROR:"));
	record.from_start = false;
	auto second = run(record, record.args(bin,cfg), state);
	assert(second.ok && second.saved && state->opened && state->bytes == 12345);
	assert(second.file == "D:\\Custom path\\test.mkv" && second.channel_name == "Test channel");
#endif
}
