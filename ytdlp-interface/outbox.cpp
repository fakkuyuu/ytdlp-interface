#include "gui.hpp"


void GUI::Outbox::create(GUI *parent, bool visible)
{
	using namespace nana;
	using ::widgets::theme;

	main_thread_id = std::this_thread::get_id();
	pgui = parent;
	// The form refreshes our colors on actual theme changes.
	Textbox::create(*parent, visible, false);
	t_render.interval(std::chrono::milliseconds {140});
	t_render.elapse([this] {
		t_render.stop();
		if(opened && !g_exiting) render();
	});
	editable(false);
	enable_caret();
	line_wrapped(true);
	set_undo_queue_length(0);
	enable_border_focused(false);
	highlight(pgui->conf.kwhilite);
	scheme().mouse_wheel.lines = 3;
	typeface(paint::font_info {"Arial", 10});
	api::effects_edge_nimbus(*this, effects::edge_nimbus::none);

	t_selcopy_flash.interval(std::chrono::milliseconds {20});
	t_selcopy_flash.elapse([this]
	{
		static color orig_bg;
		static double steps {1000};
		static int iterations {0};
		static bool increasing, active {false};
		if(!active)
			orig_bg = scheme().selection;
		active = true;
		scheme().selection = orig_bg.blend(theme::fmbg, 1.0 - steps / 1000);
		api::refresh_window(*this);
		if(increasing)
			steps += 100;
		else steps -= 350;
		if(steps >= 1000)
		{
			steps = 1000;
			iterations++;
			increasing = false;
		}
		if(steps <= 0)
		{
			steps = 0;
			increasing = true;
		}
		if(iterations == 1)
		{
			steps = 1000;
			iterations = 0;
			increasing = false;
			scheme().selection = orig_bg;
			api::refresh_window(*this);
			t_selcopy_flash.stop();
			active = false;
		}
	});

	t_cmdcopy_flash.interval(std::chrono::milliseconds {20});
	t_cmdcopy_flash.elapse([this]
	{
		using namespace nana;
		static color orig_bg;
		static double steps {1000};
		static int iterations {0};
		static bool increasing, active {false};
		if(!active)
			orig_bg = scheme().selection;
		active = true;
		auto ca {colored_area_access()};
		auto p {ca->get(0)};
		p->count = 1;
		p->fgcolor = (conf.kwhilite ? (theme::is_dark() ? theme::path_link_fg : color {"#569"}) : theme::tbfg).blend(theme::fmbg, 1.0 - steps / 1000);
		api::refresh_window(*this);
		if(increasing)
			steps += 100;
		else steps -= 300;
		if(steps >= 1000)
		{
			steps = 1000;
			iterations++;
			increasing = false;
		}
		if(steps <= 0)
		{
			steps = 0;
			increasing = true;
		}
		if(iterations == 1)
		{
			steps = 1000;
			iterations = 0;
			increasing = false;
			scheme().selection = orig_bg;
			api::refresh_window(*this);
			t_cmdcopy_flash.stop();
			active = false;
		}
	});

	events().dbl_click([&](const nana::arg_mouse &arg)
	{
		if(arg.is_left_button())
		{
			pgui->show_queue();
		}
	});

	events().key_char([&](const nana::arg_keyboard &arg)
	{
		using namespace nana;

		if(arg.key == nana::keyboard::copy)
		{
			if(!t_selcopy_flash.started())
				t_selcopy_flash.start();
		}
	});

	events().mouse_up([&](const nana::arg_mouse &arg)
	{
		using namespace nana;
		using ::widgets::theme;

		if(arg.button == mouse::right_button)
		{
			::widgets::Menu m;
			m.item_pixels(24);			

			m.append("Copy selection", [&](menu::item_proxy)
			{
				if(!t_selcopy_flash.started())
					t_selcopy_flash.start();
				copy();
			}).enabled(selected());

			if(commands.contains(current_))
			{
				m.append("Copy command line", [this](menu::item_proxy)
				{
					if(!view.offset && !t_cmdcopy_flash.started())
						t_cmdcopy_flash.start();
					util::set_clipboard_text(pgui->hwnd, to_wstring(commands[current_]));
				}).enabled(arg.window_handle == handle());

				m.append_splitter();
			}

			if(view.offset || full)
			{
				m.append("Show full output", [this](menu::item_proxy)
				{
					full = !full;
					view.reset();
					render();
				}).checked(full);
			}
			m.append("Copy full output", [this](menu::item_proxy)
			{
				util::set_clipboard_text(pgui->hwnd, to_wstring(buffers[current_]));
			});
			m.append("Keyword highlighting", [this](menu::item_proxy)
			{
				conf.kwhilite = !conf.kwhilite;
				highlight(conf.kwhilite);
				decorate();
			}).checked(conf.kwhilite);

			m.append("Limited buffer size", [this](menu::item_proxy)
			{
				conf.limit_output_buffer = !conf.limit_output_buffer;
			}).checked(conf.limit_output_buffer);

			m.popup_await(*this, arg.pos.x, arg.pos.y);
		}
	});
}


void GUI::Outbox::hide_output()
{
	opened = false;
	full = false;
	t_render.stop();
	widget::hide();
	pgui->overlay.hide();
}


void GUI::Outbox::show(std::wstring url)
{
	if(url != current_) full = false;
	current_ = std::move(url);
	opened = true;
	render();
}


void GUI::Outbox::schedule(const std::wstring &url)
{
	// Never touch the wrapped text control on a hidden / background row.
	if(opened && url == current_ && !t_render.started()) t_render.start();
}


void GUI::Outbox::update_theme()
{
	refresh_theme();
	if(opened) decorate();
}


void GUI::Outbox::decorate()
{
	auto ca = colored_area_access();
	ca->clear();
	const auto &text = view.shown;
	if(conf.kwhilite && !text.empty())
	{
		auto normal = widgets::theme::is_dark() ? widgets::theme::path_link_fg : nana::color {"#569"};
		auto error = widgets::theme::is_dark() ? nana::color {"#f99"} : nana::color {"#832"};
		if(text.starts_with("[GUI]") || text.starts_with("ytdlp.exe not found:"))
		{
			auto p = ca->get(0);
			p->count = 1;
			p->fgcolor = text.starts_with("[GUI]") ? normal : error;
		}
		const auto last = text.rfind("\n[GUI] ");
		if(last != text.npos && text_line_count() >= 2)
		{
			const auto row = text_line_count() - (text.ends_with('\n') ? 2 : 1);
			auto p = ca->get(row);
			p->count = 1;
			p->fgcolor = text.find("WM_CLOSE", last) == text.npos ? normal : error;
		}
	}
	nana::API::refresh_window(*this);
}


void GUI::Outbox::register_keywords(std::string_view text)
{
	// Register each tag once, including for logs restored from the queue.
	// Some FFmpeg prefixes contain a different address on every line.
	while(!text.empty() && keywords.size() < 128)
	{
		auto end = text.find('\n');
		auto line = text.substr(0, end);
		if(line.starts_with('['))
		{
			auto close = line.find(']');
			if(close > 1 && close < 64)
			{
				auto word = line.substr(0, close + 1);
				if(word != "[GUI]" && word != "[download]" && word.find(" @ ") == word.npos &&
					keywords.emplace(word).second)
					set_keyword(std::string(word));
			}
		}
		if(end == text.npos) break;
		text.remove_prefix(end + 1);
	}
}


void GUI::Outbox::render()
{
	if(empty() || !opened) return;
	const auto &buffer = buffers[current_];
	if(buffer.empty())
	{
		if(visible()) widget::hide();
		pgui->overlay.show();
		return;
	}
	if(rendered_url != current_)
	{
		view.reset();
		rendered_url = current_;
	}
	const auto edit = view.sync(buffer, full, [&](std::string_view text) {
		register_keywords(text);
		colored_area_access()->clear();
		textbox::caption(std::string(text));
	}, [&](std::string_view tail) {
		register_keywords(tail);
		textbox::append(std::string(tail), false);
	});
	if(edit == output_view::edit::replace)
	{
		if(!view.shown.starts_with("[json") && text_line_count() && scroll_operation()->visible(true))
		{
			editable(true);
			caret_pos({0, static_cast<unsigned>(text_line_count() - 1)});
			editable(false);
		}
		select(false);
	}
	if(edit != output_view::edit::none || !visible()) decorate();
	if(!visible()) widget::show();
	if(pgui->overlay.visible()) pgui->overlay.hide();
}


void GUI::Outbox::append(std::wstring url, std::string text)
{
	if(text.empty() || empty() || g_exiting) return;
	if(std::this_thread::get_id() != main_thread_id)
	{
		std::pair<std::wstring, std::string> args {std::move(url), std::move(text)};
		SendMessage(pgui->hwnd, WM_OUTBOX_APPEND, reinterpret_cast<WPARAM>(this), reinterpret_cast<LPARAM>(&args));
		return;
	}
	auto &buf = buffers[url];
	if(buf.empty() && text.starts_with("[GUI]"))
	{
		auto pos = text.find('"');
		if(pos != text.npos) commands[url] = text.substr(pos, text.find_last_not_of("\r\n") - pos + 1);
	}
	const auto dropped = output_view::append(buf, text, conf.limit_output_buffer ? conf.output_buffer_size : 0);
	if(dropped && url == rendered_url) view.trimmed(dropped);
	schedule(url);
}


void GUI::Outbox::caption(std::string text, std::wstring url)
{
	if(empty() || g_exiting) return;
	if(std::this_thread::get_id() != main_thread_id)
	{
		std::pair<std::wstring, std::string> args {std::move(url), std::move(text)};
		SendMessage(pgui->hwnd, WM_OUTBOX_REPLACE, reinterpret_cast<WPARAM>(this), reinterpret_cast<LPARAM>(&args));
		return;
	}
	if(url.empty()) url = current_;
	buffers[url] = std::move(text);
	if(rendered_url == url) view.reset();
	schedule(url);
}


void GUI::Outbox::erase(std::wstring url)
{
	buffers.erase(url);
	commands.erase(url);
	if(buffers.size() == 1) current_.clear();
}


void GUI::Outbox::clear(std::wstring url)
{
	caption(std::string{}, std::move(url));
}
