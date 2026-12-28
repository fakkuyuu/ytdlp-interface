#include "../ytdlp-interface/queue_status_cell.hpp"
#include "../ytdlp-interface/queue_drag.hpp"
#include "../ytdlp-interface/history_preview.hpp"
#include <nana/gui/widgets/label.hpp>
#include <nana/gui/widgets/form.hpp>
#include <nana/paint/pixel_buffer.hpp>
#include <cassert>
#include <chrono>
#include <iostream>
#include <nana/gui/drawing.hpp>
#include <set>

#include "../ytdlp-interface/format_selection.hpp"
#include "../ytdlp-interface/live_archive_cell.hpp"
#include <windows.h>
#include <process.h>
#include <cstdlib>
#include <exception>
#include <string_view>

#include "../ytdlp-interface/output_view.hpp"
#include <nana/gui/widgets/textbox.hpp>
#include <nana/gui/widgets/panel.hpp>
#include <nana/gui/widgets/progress.hpp>
#include <nana/gui/widgets/button.hpp>

static void test_download_folder_row()
{
	for(auto width : {860u, 1400u})
	{
		nana::form fm{nana::rectangle{10,10,width,220}};
		nana::label caption{fm, "Download folder:"}, path{fm, "C:\\Sample Folder"};
		nana::button open{fm, "Open"};
		fm.div(output_view::options_layout);
		fm["l_out"] << caption;
		fm["l_outpath"] << path;
		fm["open_folder"] << open;
		fm.collocate();
		fm.show();
		assert(path.visible() && open.visible() && path.size().width > 0 && open.size().width > 0);
		assert(open.pos().y == path.pos().y && open.size().height == path.size().height);
		assert(path.pos().x + int(path.size().width) < open.pos().x);
		assert(open.pos().x + open.size().width <= fm.size().width);
	}
	std::cout << "Download folder: Open button to the right of path at both widths OK" << std::endl;
}

static void test_output_switches()
{
	nana::form fm{nana::rectangle{10,10,940,700}};
	nana::panel<false> queue{fm};
	nana::textbox output{fm};
	nana::progress bar{fm};
	fm.div(output_view::layout);
	fm["Top"].fasten(queue).fasten(output);
	fm["prog"] << bar;
	output.editable(false);
	output.line_wrapped(true);
	output.hide();
	fm.collocate();
	fm.show();
	bar.amount(1000);
	bar.value(365);
	const auto bar_y = bar.pos().y;
	const auto height = queue.size().height;
	assert(bar.visible() && bar.size().height && bar_y >= int(height) && height > 0);
	std::string log;
	while(log.size() < 4 * 1024 * 1024)
		log += "[download] Sample recording 1920x1080 60fps 1.37x ETA 02:59:04   part 1049\n";
	output_view::cache cache;
	int loads = 0, appends = 0;
	auto before = std::chrono::steady_clock::now();
	for(int n = 0; n < 25; ++n)
	{
		queue.hide();
		if(n == 10) log += "Another line from FFmpeg\n";
		cache.sync(log, false, [&](std::string_view text) {
			output.caption(std::string(text));
			++loads;
		}, [&](std::string_view tail) {
			output.append(std::string(tail), false);
			++appends;
		});
		output.show();
		assert(output.visible() && bar.visible() && bar.pos().y == bar_y && bar.value() == 365);
		output.hide();
		queue.show();
		assert(queue.visible() && height == queue.size().height && bar.visible() && bar.pos().y == bar_y);
	}
	assert(loads == 1 && appends == 1 && cache.shown.ends_with("Another line from FFmpeg\n"));
	std::cout << "Output switch: 25 Nana round trips, 4 MiB log, one load, one append, stable progress bar, elapsed_ms="
		<< std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - before).count() << std::endl;
}

static void test_archive_colors()
{
	using namespace live_watch;
	nana::form fm{nana::rectangle{20, 20, 640, 240}};
	nana::listbox table{fm, nana::rectangle{0, 0, 625, 225}};
	for(auto title : {"Started", "Channel", "Title", "Result", "Archive"}) table.append_header(title, 120);
	table.at(0).append({"date","channel","title","Saved",""});
	auto row = table.at(0).back();
	fm.show();
	queue_appearance::settings colors;
	for(bool dark : {false, true})
	{
		const auto &palette = colors.colors(dark);
		assert(!archive_cell({}, false, palette, dark).custom_format);
		std::set<unsigned> backgrounds;
		for(const archive_info &state : std::vector<archive_info>{
			{"was_live","public"}, {"post_live","public"}, {"is_live","public"},
			{"","private"}, {"","removed"}, {"","subscriber_only"}, {"","unavailable"}})
		{
			auto cell = archive_cell(state, false, palette, dark);
			assert(cell.custom_format);
			const auto color = cell.custom_format->bgcolor;
			assert(cell.custom_format->fgcolor == queue_columns::readable_text(color));
			const auto rgb = color.px_color().value & 0xffffff;
			assert(backgrounds.insert(rgb).second);
			row.text(4, std::move(cell));
			assert(row.text(4) == state.label() && row.text(3) == "Saved");
			nana::API::refresh_window(table);
			nana::paint::graphics graph;
			assert(nana::API::window_graphics(table, graph));
			nana::paint::pixel_buffer pixels;
			assert(pixels.open(graph.handle()));
			unsigned count = 0;
			for(unsigned y = 0; y < pixels.size().height; ++y)
				for(unsigned x = 0; x < pixels.size().width; ++x)
					if((pixels[y][x].value & 0xffffff) == rgb) { assert(x >= 480); ++count; }
			assert(count > 100);
		}
		row.text(4, archive_cell({}, true, palette, dark));
		assert(row.text(4) == "Checking...");
	}
	std::cout << "Archive: five columns, seven distinct status colors in both themes" << std::endl;
}

static void formats_dialog(bool legacy, bool hide, bool video, std::vector<int> &saved)
{
	nana::form fm{nana::rectangle{20, 20, 700, 260}};
	nana::listbox formats{fm, nana::rectangle{0, 0, 680, 240}};
	formats.checkable(true);
	for(auto col : {"format", "acodec", "vcodec", "ext", "fps", "ch", "vbr", "abr", "tbr", "asr", "filesize"})
		formats.append_header(col, 55);
	formats.append({"Audio only", "Video only"});
	for(auto fmt : {"91", "92", "93", "94", "300", "301"})
		formats.at(0).append({fmt, "aac", "avc", "mp4", "30", "---", "---", "---", "900", "---", "---"});
	if(hide)
		for(auto id : {5, 6, 7, 9, 10}) formats.column_at(id).visible(false);
	if(!video) formats.erase(2);
	formats.erase(1);
	if(video)
	{
		formats.at(1).append({"v1"});
		formats.at(1).append({"v2"});
	}
	format_selection::restore_columns(formats, saved);
	const std::vector<int> layout {2, 0, 1, 3, 8, 5, 6, 7, 4, 9, 10};
	if(!legacy)
	{
		if(saved.empty())
		{
			formats.move_column(1, 0);
			formats.move_column(2, 1);
			formats.move_column(8, 4);
			formats.move_column(4, 8);
		}
		else assert(format_selection::column_order(formats) == layout);
		auto invalid = layout;
		invalid.back() = 2;
		format_selection::restore_columns(formats, invalid);
		assert(format_selection::column_order(formats) == layout);
		assert(!format_selection::audio_header(formats, nana::listbox::index_pair{}));
		formats.at(0).at(0).check(true);
		auto last = formats.at(0).back();
		last.check(true);
		format_selection::choose(formats, last, true);
		assert(formats.checked().size() == 1 && last.checked());
		if(video)
		{
			formats.at(1).at(0).check(true);
			auto v = formats.at(1).back();
			v.check(true);
			format_selection::choose(formats, v, false);
			assert(formats.checked().size() == 1 && v.checked());
		}
	}
	bool closed = false;
	fm.events().unload([&] {
		if(legacy)
		{
			// Probe r24 in a separate process. An exception from Nana's
			// noexcept position(true) cannot be caught by the caller.
			for(size_t i = 0; i < formats.column_size(); ++i)
			{
				auto &column = formats.column_at(i);
				auto previous = std::get_terminate();
				if(!column.visible())
				{
					std::cerr << "r24 probing hidden column " << i << " on close" << std::endl;
					std::set_terminate([] {
						std::cerr << "r24 hidden column on close: std::terminate" << std::endl;
						std::_Exit(86);
					});
				}
				auto position = column.position(true);
				std::set_terminate(previous);
				saved.push_back(static_cast<int>(position));
			}
		}
		else saved = format_selection::column_order(formats);
		closed = true;
	});
	fm.show();
	SendMessageW(reinterpret_cast<HWND>(fm.native_handle()), WM_CLOSE, 0, 0);
	assert(closed && (legacy || saved == layout));
}

int main(int argc, char **argv)
{
	std::vector<int> format_order;
	if(argc == 2 && std::string_view(argv[1]) == "--r24-close")
	{
		formats_dialog(true, true, false, format_order);
		return 0;
	}
	test_download_folder_row();
	test_output_switches();
	test_archive_colors();
	const auto result = _spawnl(_P_WAIT, argv[0], argv[0], "--r24-close", static_cast<char*>(nullptr));
	// Allow a future Nana version that handles hidden columns gracefully.
	assert(result == 86 || result == 0);
	std::cout << "r24 close probe result: " << result << std::endl;
	for(int i = 0; i < 12; ++i)
		formats_dialog(false, i % 3 != 2, i % 3 == 1, format_order);
	std::cout << "r25: 12 formats WM_CLOSE cycles passed with restored order" << std::endl;

	nana::form form{nana::rectangle{20, 20, 360, 140}};
	nana::listbox list{form, nana::rectangle{0, 0, 350, 130}};
	list.append_header("Title", 140);
	list.append_header("Status", 160);
	list.at(0).append({"Example", ""});
	auto row = list.at(0).back();
	form.show();

	for(bool dark : {true, false})
	{
		queue_appearance::settings options;
		auto &palette = options.colors(dark);
		palette[0] = 0xff60f8;
		nlohmann::json saved = options;
		auto loaded = nlohmann::json::parse(saved.dump()).get<queue_appearance::settings>();
		assert(loaded.colors(dark) == palette && loaded.alternate_rows);
		assert(queue_columns::status_cell("queued", palette).custom_format->fgcolor == nana::colors::black);
		assert(queue_columns::status_cell("queued", palette).custom_format->bgcolor == nana::color{static_cast<nana::color_rgb>(0xff60f8)});
		std::set<unsigned> distinct;
		for(const char *status : {"queued", "getting data", "done", "error", "stopped"})
		{
			auto cell = queue_columns::status_cell(status, palette);
			assert(cell.custom_format);
			auto rgb = cell.custom_format->bgcolor.px_color().value & 0xffffff;
			assert(distinct.insert(rgb).second);
			row.text(1, std::move(cell));
			nana::API::refresh_window(list);
			nana::paint::graphics graph;
			assert(nana::API::window_graphics(list, graph));
			nana::paint::pixel_buffer pixels;
			assert(pixels.open(graph.handle()));
			unsigned matches = 0;
			for(unsigned y = 0; y < pixels.size().height; ++y)
				for(unsigned x = 0; x < pixels.size().width; ++x)
					if((pixels[y][x].value & 0xffffff) == rgb)
					{
						assert(x >= 140);
						++matches;
					}
			assert(matches > 100);
		}
		assert(!queue_columns::status_cell("skip", palette).custom_format);
	}

	list.at(0).append({"Alpha", ""});
	list.at(0).append({"Zulu", ""});
	nana::color normal{nana::colors::white}, text{nana::colors::black};
	queue_appearance::settings options;
	options.light[queue_appearance::stripe] = 0x8be5db;
	auto stripe = queue_columns::alternate_background(options.light, normal, text);
	auto paint_rows = [&] {
		queue_columns::for_each_display_row(list, [&](auto item, size_t pos) {
			item.bgcolor(options.alternate_rows && pos % 2 ? stripe : normal);
		});
	};
	paint_rows();
	assert(list.at(0).at(1).bgcolor() == stripe);
	list.sort_col(0);
	paint_rows();
	assert(row.bgcolor() == stripe && list.at(0).at(1).bgcolor() == normal);
	list.erase(list.at(0).at(1));
	paint_rows();
	assert(row.bgcolor() == normal && list.at(0).back().bgcolor() == stripe);
	options.alternate_rows = false;
	paint_rows();
	assert(list.at(0).back().bgcolor() == normal);
	auto saved = nlohmann::json(options);
	assert(!nlohmann::json::parse(saved.dump()).get<queue_appearance::settings>().alternate_rows);

	// Compare the old per-cell updates with the startup row update on a real list.
	list.clear();
	list.unsort();
	for(int i = 2; i < 12; ++i) list.append_header(std::to_string(i), 80);
	for(int i = 0; i < 63; ++i) list.at(0).append({std::to_string(i)});
	unsigned paints = 0;
	nana::drawing counter{list};
	counter.draw([&](nana::paint::graphics &) { ++paints; });
	auto populate = [&](bool batched) {
		paints = 0;
		const auto start = std::chrono::steady_clock::now();
		for(auto item : list.at(0))
		{
			std::array<std::string, 11> columns;
			columns.fill(batched ? "restored" : "previous");
			auto set_cell = [&](size_t col, std::string text) { item.text(col, std::move(text)); };
			if(batched) queue_columns::apply_line(list, true, columns, set_cell);
			else for(size_t col = 0; col < columns.size(); ++col) set_cell(col + 1, std::move(columns[col]));
		}
		auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
		std::cout << (batched ? "Batched" : "Per-cell") << " 63 rows: " << paints << " repaints, " << ms.count() << " ms\n";
		return paints;
	};
	auto previous = populate(false);
	auto current = populate(true);
	assert(current > 0 && current < previous);
	for(auto item : list.at(0)) assert(item.text(11) == "restored");
	list.auto_draw(false);
	paints = 0;
	std::array<std::string, 2> partial {"website", "title"};
	queue_columns::apply_line(list, false, partial, [&](size_t col, std::string text) {
		list.at(0).back().text(col, std::move(text));
	});
	assert(paints == 0);
	list.auto_draw(true);

	// Exercise row hit-testing and reordering on the same Nana list used by the GUI.
	list.clear();
	auto cat = list.at(0);
	for(auto title : {"Zulu", "Alpha", "Mike"})
	{
		cat.append({std::to_string(cat.size() + 1), title});
		auto item = cat.back();
		item.value(std::string(title));
		item.text(11, std::string("date-") + title);
	}
	auto other = list.append("Playlist");
	other.append({"1", "Untouched"});
	other.back().value(std::string("other"));
	auto at_title = [&](size_t display_row) {
		for(int y = 0; y < int(list.size().height); ++y)
		{
			auto hit = list.cast({160, y});
			if(hit.cat == 0 && hit.item == display_row) return hit;
		}
		std::abort();
	};
	auto set_cell = [](auto item, size_t col, std::string s) { item.text(col, std::move(s)); };
	auto drag = [&](size_t from, size_t to) {
		auto source = list.index_cast(at_title(from), true);
		cat.at(source.item).select(true);
		return queue_drag::move<std::string>(list, source, at_title(to), set_cell);
	};
	cat.at(0).check(true);
	assert(drag(0, 2));
	assert(cat.at(2).value<std::string>() == "Zulu" && cat.at(2).checked() && cat.at(2).selected());
	assert(drag(2, 0));
	list.sort_col(1, true); // Zulu, Mike, Alpha
	assert(!drag(0, 0) && list.sort_col() == 1);
	assert(drag(0, 2) && list.sort_col() == nana::npos);
	std::array<std::string, 3> expected {"Mike", "Alpha", "Zulu"};
	for(size_t i = 0; i < expected.size(); ++i)
	{
		auto item = cat.at(i);
		assert(cat.index_cast(i, true) == i && item.value<std::string>() == expected[i]);
		assert(item.text(0) == std::to_string(i+1) && item.text(1) == expected[i]);
		assert(item.text(11) == "date-" + expected[i] && item.checked() == (i == 2));
	}
	assert(other.back().value<std::string>() == "other");
	assert(!queue_drag::move<std::string>(list, cat.back().pos(), other.back().pos(), set_cell));

	const std::wstring emoji_title = L"Let the lens cook \U0001f4f8\U0001f525 日本語";
	const std::string legacy_title = "Let the lens cook \xed\xa0\xbd\xed\xb3\xb8\xed\xa0\xbd\xed\xb4\xa5 日本語";
	assert(history_preview::decode(legacy_title) == emoji_title);
	assert(history_preview::decode("Let the lens cook \xf0\x9f\x93\xb8\xf0\x9f\x94\xa5 日本語") == emoji_title);
	assert(history_preview::decode("a\xed\xa0\xbdZ").back() == L'Z');
	assert(nana::to_wstring(history_preview::tooltip(emoji_title)) == emoji_title);
	// Six ASCII bytes put the first invalid surrogate byte at offset 7.
	const std::string old_cell = "Sample\xed\xa0\xbd\xed\xb9\x8c";
	const std::string valid = "Sample\xf0\x9f\x99\x8c";
	bool reproduced = false;
	try { (void)nlohmann::json(old_cell).dump(); }
	catch(const nlohmann::json::type_error &error) { reproduced = error.id == 316; }
	assert(reproduced && queue_text::storage(old_cell) == valid);
	assert(queue_text::display(valid) == old_cell && queue_text::display(old_cell) == old_cell);
	for(const std::string s : {valid, valid + " 日本語 " + valid, std::string("Test"), std::string{}})
	{
		auto label = queue_text::storage(queue_text::display(s));
		assert(label == s && nlohmann::json::parse(nlohmann::json(label).dump()) == s);
	}
	assert(queue_text::storage("A\xa0Z").ends_with("Z"));
	assert(queue_text::storage(legacy_title) == "Let the lens cook \xf0\x9f\x93\xb8\xf0\x9f\x94\xa5 日本語");
	std::cout << "Queue text: reproduced JSON 316 and preserved emoji across display and storage" << std::endl;
	nana::label preview{form};
	auto measure = [](const std::wstring &s) { return s.size(); };
	auto summary = history_preview::caption(L"Restore: ", emoji_title, L" + 8 more", 100, measure);
	preview.caption(summary);
	assert(preview.caption_wstring() == L"Restore: " + emoji_title + L" + 8 more");
	assert(history_preview::caption(L"", L"a\U0001f4f8bc", L"", 3, measure) == L"a\u2026");
	assert(history_preview::caption(L"", L"a\U0001f4f8bc", L"", 4, measure) == L"a\U0001f4f8\u2026");
}
