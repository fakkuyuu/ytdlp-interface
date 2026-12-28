#include "gui.hpp"
#include "queue_access.hpp"
#include "queue_columns.hpp"
#include "queue_channel.hpp"
#include "queue_archive.hpp"
#include "live_watch.hpp"
#include "queue_text.hpp"
#include "queue_drag.hpp"
#include "history_preview.hpp"
#include "local_encode.hpp"
#include <codecvt>
#include <nana/gui/filebox.hpp>


void GUI::queue_make_listbox()
{
	using namespace nana;
	using namespace util;
	using ::widgets::theme;

	lbq.sortable(true);
	lbq.hilight_checked(true);
	lbq.typeface(paint::font_info {"Calibri", 12});
	lbq.scheme().item_height_ex = 8;
	lbq.append_header("#", scale(30));
	lbq.append_header("Website", scale(20 + !conf.col_site_text * 10) * conf.col_site_icon + scale(110) * conf.col_site_text);
	lbq.append_header("Media title", scale(584));
	lbq.append_header("Status", scale(116));
	lbq.append_header("ETA", scale(80));
	lbq.append_header("Format", scale(130));
	lbq.append_header("Format note", scale(150));
	lbq.append_header("Ext", scale(60));
	lbq.append_header("Filesize", scale(100));
	lbq.append_header("Channel", scale(180));
	lbq.append_header("Upload date", scale(110));
	lbq.append_header("Date added", scale(150));
	lbq.append_header("Archive", scale(142));
	lbq.column_movable(true);
	lbq.column_resizable(true);
	const auto order = queue_archive::order(conf.column_order);
	for(size_t i = 0; i < lbq.column_size(); ++i)
	{
		if(lbq.column_at(i, true).position(false) != order[i]) lbq.move_column(order[i], i);
		if(i < conf.column_widths.size())
			lbq.column_at(i).width(scale(std::clamp(conf.column_widths[i], 16u, 8192u)));
		lbq.set_sort_compare(i, [i](const std::string &a, std::any *, const std::string &b, std::any *, bool reverse)
		{
			return queue_columns::less(i,a,b,reverse);
		});
	}
	lbq.column_at(9).visible(conf.col_channel);
	lbq.column_at(10).visible(conf.col_uploaded);
	lbq.column_at(11).visible(conf.col_added);
	lbq.column_at(queue_archive::column).visible(conf.col_archive);
	lbq.column_at(4).visible(conf.col_eta);
	lbq.column_at(5).visible(conf.col_format);
	lbq.column_at(6).visible(conf.col_format_note);
	lbq.column_at(7).visible(conf.col_ext);
	lbq.column_at(8).visible(conf.col_fsize);
	lbq.column_at(0).text_align(align::center);
	lbq.at(0).inline_factory(1, pat::make_factory<inline_widget>());

	lbq.events().resized([this](const arg_resized &arg) { adjust_lbq_headers(); });

	lbq.events().dbl_click([this](const arg_mouse &arg)
	{
		if(arg.is_left_button())
		{
			const auto hovered {lbq.cast(point(arg.pos.x, arg.pos.y))};
			if(!hovered.empty() && !hovered.is_category())
			{
				show_output();
				drag_url.clear();
			}
		}
	});

	lbq.events().mouse_down([this](const arg_mouse &arg)
	{
		drag_url.clear();
		drag_scroll.stop();
		const auto hovered {lbq.cast(point(arg.pos.x, arg.pos.y))};

		if(!hovered.is_category())
		{
			if(hovered.empty())
			{
				if(arg.is_left_button() && !last_selected.empty())
				{
					if(arg.pos.y > dpi_scale(21)) // if below header
						last_selected.clear();
				}
			}
			else
			{
				auto hovitem {lbq.at(lbq.index_cast(hovered, true))};
				auto url {hovitem.value<lbqval_t>().url};
				if(arg.button == mouse::left_button && !arg.ctrl && !arg.shift && url != qurl)
				{
					bottoms.show(url);
					outbox.current(url);
					qurl = url;
					l_url.update_caption();
				}

				if(arg.is_left_button() && !arg.ctrl && !arg.shift && queue_loaded)
					drag_url = url;
			}
		}
	});

	lbq.events().selected([this](const arg_listbox &arg)
	{
		if(clearing_completed) return;
		auto sel {lbq.selected()};
		if(arg.item.selected())
		{
			if(!sel.empty() && arg.item.pos() == sel.front())
			{
				last_selected = arg.item.value<lbqval_t>().url;
				const auto &url {arg.item.value<lbqval_t>().url};
				outbox.current(url);
				if(url != qurl)
				{
					bottoms.show(url);
					qurl = url;
					l_url.update_caption();
				}
			}
		}
		else if(last_selected.empty())
			arg.item.select(true);
	});

	lbq.set_deselect([&](mouse btn) { return btn == mouse::left_button; });

	auto move_dragged = [this](nana::point pos)
	{
		if(drag_url.empty() || thr_queue_remove.joinable() || clearing_completed) return false;
		std::unique_lock access {queue_access::mutex, std::try_to_lock};
		if(!access.owns_lock()) return false;
		auto anchor = lbq.item_from_value(drag_url);
		if(anchor == lbq.empty_item || !anchor.selected() || lbq.selected().size() != 1) return false;
		if(!queue_drag::move<lbqval_t>(lbq, anchor.pos(), lbq.cast(pos),
			[this](auto item, size_t col, std::string value) { lbq.set_queue_cell(item, col, std::move(value)); }))
			return false;
		lbq.mark_rows_dirty();
		lbq.refresh_queue_rows();
		save_queue = true;
		return true;
	};

	drag_scroll.interval(std::chrono::milliseconds{100});
	drag_scroll.elapse([this, move_dragged]
	{
		if(drag_url.empty() || !(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000))
		{
			drag_url.clear();
			drag_scroll.stop();
			return;
		}
		auto pos = api::cursor_position();
		api::calc_window_point(lbq, pos);
		auto hit = lbq.cast(pos);
		if(hit.empty() || hit.is_category()) return;
		auto cat = lbq.at(hit.cat);
		auto visible = lbq.visibles();
		if(visible.empty()) return;
		bool down = pos.y >= static_cast<int>(lbq.size().height) - scale(24);
		if(!down && pos.y > scale(48)) return;
		auto edge = down ? visible.back() : visible.front();
		if(edge.cat != hit.cat || edge.is_category() ||
			(down ? edge.item + 1 >= cat.size() : edge.item == 0)) return;
		if(down) ++edge.item; else --edge.item;
		lbq.scroll(down, lbq.index_cast(edge, true));
		move_dragged(pos);
	});
	lbq.events().mouse_move([this, move_dragged](const arg_mouse &arg)
	{
		if(!arg.is_left_button() || drag_url.empty()) return;
		if(move_dragged(arg.pos) && !drag_scroll.started()) drag_scroll.start();
	});

	lbq.events().mouse_up([this, move_dragged](const arg_mouse &arg)
	{
		if(arg.is_left_button() && arg.pos.y <= util::scale(30)) save_queue = true;
		if(arg.is_left_button())
		{
			move_dragged(arg.pos);
			drag_url.clear();
			drag_scroll.stop();
		}
		else if(arg.button == mouse::right_button)
		{
			auto url {queue_pop_menu(arg.pos.x, arg.pos.y)};
			if(!url.empty())
			{
				lbq.auto_draw(false);
				queue_remove_item(url);
				lbq.auto_draw(true);
			}
		}
	});

	lbq.events().mouse_leave([this] { drag_scroll.stop(); });
}


std::vector<std::wstring> GUI::selected_queue_urls()
{
	std::vector<std::wstring> urls;
	for(const auto &pos : lbq.selected())
		urls.push_back(lbq.at(pos).value<lbqval_t>().url);
	return urls;
}


void GUI::copy_queue_urls(const std::vector<std::wstring> &urls)
{
	std::wstring text;
	for(const auto &url : urls)
	{
		if(!text.empty()) text += L"\r\n";
		text += url;
	}
	util::set_clipboard_text(hwnd, text);
}


std::wstring GUI::queue_pop_menu(int x, int y)
{
	using namespace nana;

	std::wstring url_of_item_to_delete;
	std::vector<std::string> watch_links;
	::widgets::Menu m;
	m.item_pixels(24);
	bool pick_local = false;
	m.append("Add local videos to encode...", [&](menu::item_proxy) { pick_local = true; });
	if(queue_checks && queue_checks->active())
	{
		m.append("Stop archive checks (" + queue_checks->progress() + ")",
			[this](menu::item_proxy) { queue_checks->stop(); }).enabled(!queue_checks->stopping());
	}
	else
	{
		auto eligible = [&](const std::wstring &url) {
			if(!bottoms.contains(url)) return std::string{};
			const auto &bot = bottoms.at(url);
			if(bot.local_file || bot.is_playlist() || bot.is_ytchan || bot.is_yttab) return std::string{};
			return queue_archive::key(nana::to_utf8(url));
		};
		std::vector<std::string> selected, all;
		for(const auto &url : selected_queue_urls())
			if(auto id = eligible(url); !id.empty()) selected.push_back(std::move(id));
		for(size_t c = 0; c < lbq.size_categ(); ++c)
			for(auto row : lbq.at(c))
				if(auto id = eligible(row.value<lbqval_t>().url); !id.empty()) all.push_back(std::move(id));
		auto begin = [this](const auto &ids) {
			if(ids.empty() || g_exiting) return;
			if(!queue_checks) queue_checks = std::make_shared<live_watch::archive_checks>();
			queue_checks->begin_queue(ids);
			if(!conf.col_archive)
			{
				conf.col_archive = true;
				lbq.column_at(queue_archive::column).visible(true);
				save_queue = true;
			}
		};
		if(!selected.empty())
			m.append(selected.size() == 1 ? "Check archive" : "Check selected archives",
				[begin, selected](menu::item_proxy) { begin(selected); });
		if(!all.empty())
			m.append("Check all archives", [begin, all](menu::item_proxy) { begin(all); });
	}
	m.append_splitter();
	auto sel {lbq.selected()};
	if(!sel.empty() && !thr_menu_start_stop.joinable())
	{
		if(sel.size() == 1)
		{
			auto item {lbq.at(sel.front())};
			auto item_name {"item #" + item.text(0)};
			auto url {item.value<lbqval_t>().url};
			auto &bottom {bottoms.current()};
			const auto is_live {bottom.vidinfo_contains("is_live") && bottom.vidinfo["is_live"] ||
							   bottom.vidinfo_contains("live_status") && bottom.vidinfo["live_status"] == "is_live"};
			static std::vector<drawerbase::listbox::item_proxy> stoppable, startable;
			std::vector<std::wstring> completed;
			stoppable.clear();
			startable.clear();
			completed.clear();
			for(auto &item : lbq.at(item.pos().cat))
			{
				const auto text {item.text(3)};
				if(text == "done")
					completed.push_back(item.value<lbqval_t>().url);
				else if(text.find("stopped") == -1 && !queue_columns::waiting_to_download(text) && text.find("error") == -1 && text.find("skip") == -1)
					stoppable.push_back(item);
				else startable.push_back(item);
			}

			if(vidsel_item.m)
				vidsel_item.m = &m;

			auto verb {btndl.caption().substr(0, 5)};
			if(verb.back() == ' ')
				verb.pop_back();
			if(item.text(3).find("stopped") != -1)
				verb = "Resume";
			m.append(verb + " " + item_name, [&, url, this](menu::item_proxy)
			{
				on_btn_dl(url);
				api::refresh_window(btndl);
			});
			m.append("Remove " + item_name, [&, url, this](menu::item_proxy)
			{
				url_of_item_to_delete = url;
			});

			fs::path file;
			if(!bottom.is_ytplaylist && !bottom.is_bcplaylist)
			{
				file = bottom.file_path();
				if(!file.empty())
				{
					if(fs::exists(file))
						m.append_splitter();
					else file.clear();
				}
			}

			m.append("Open folder of " + item_name, [&, file](menu::item_proxy)
			{
				if(!file.empty())
				{
					auto comres {CoInitialize(0)};
					if(comres == S_OK || comres == S_FALSE)
					{
						auto pidlist {ILCreateFromPathW(file.wstring().data())};
						SHOpenFolderAndSelectItems(pidlist, 0, 0, 0);
						ILFree(pidlist);
						CoUninitialize();
					}
					else ShellExecuteW(NULL, L"open", bottom.outpath.wstring().data(), NULL, NULL, SW_NORMAL);
				}
				else
				{
					if(bottom.is_ytplaylist && fs::exists(bottom.printed_path))
						ShellExecuteW(NULL, L"open", bottom.printed_path.wstring().data(), NULL, NULL, SW_NORMAL);
					else ShellExecuteW(NULL, L"open", bottom.outpath.wstring().data(), NULL, NULL, SW_NORMAL);
				}
			});

			if(!file.empty()) m.append("Open file of " + item_name, [&, file](menu::item_proxy)
			{
				ShellExecuteW(NULL, L"open", file.wstring().data(), NULL, NULL, SW_NORMAL);
			});

			if(!bottom.local_file && !bottom.started && !bottom.is_ytplaylist && !bottom.is_bcplaylist && !bottom.is_ytchan &&
				!bottom.is_yttab && !bottom.is_bcchan)
			{
				m.append("Set file name of " + item_name, [&](menu::item_proxy)
				{
					bottom.browse_for_filename();
				});
			}

			if(!bottom.outfile.empty())
			{
				m.append("Clear custom filename", [&, url](menu::item_proxy)
				{
					bottom.outfile.clear();
					l_outpath.tooltip("");
					if(bottoms.contains(url) && bottoms.at(url).vidinfo_contains("title"))
						lbq.item_from_value(url).text(2, bottoms.at(url).vidinfo["title"].get<std::string>());
				});
			}

			if(!bottom.local_file && (item.text(3) != "error" || !bottom.vidinfo.empty()))
			{
				m.append_splitter();
				if(bottom.is_ytplaylist || bottom.is_bcplaylist || bottom.is_scplaylist || bottom.is_gen_playlist)
				{
					auto count {bottom.playlist_selection.size()};
					std::string item_text {(bottom.is_ytplaylist || bottom.is_gen_playlist ? "Select videos (" : "Select songs (") + (count && !bottom.playlist_info.empty() ?
						std::to_string(bottom.playlist_selected()) + '/' + std::to_string(count) + ")" : "getting data...)")};

					auto mitem = m.append(item_text, [this](menu::item_proxy)
					{
						fm_playlist();
					}).enabled(count && !bottom.playlist_info.empty());

					if(!count || bottom.playlist_info.empty())
					{
						mitem.enabled(false);
						vidsel_item = {&m, mitem.index()};
					}
					else m.append("Split playlist (add videos to queue)", [&, count, url](menu::item_proxy)
					{
						lbq.item_from_value(url).select(false);
						url_of_item_to_delete = url;
						lbq.auto_draw(false);
						auto cat {lbq.append(item.text(2))};
						cat.inline_factory(1, nana::pat::make_factory<inline_widget>());
						auto batch = nlohmann::json::array();
						std::wstring first_url_in_list;
						for(unsigned n {0}; n < count; n++)
						{
							if(bottom.playlist_selection[n])
							{
								auto url {to_wstring(bottom.playlist_info["entries"][n]["url"].get<std::string>())};
								if(!n) first_url_in_list = url;
								add_url(url, false, false, cat.position(), false, &batch);
							}
						}
						record_additions(batch);
						queue_save();
						if(!first_url_in_list.empty())
							lbq_erase_url_to_select = first_url_in_list;
						lbq.auto_draw(true);
					});
				}
				else if(bottom.is_yttab)
				{
					m.append("Treat as playlist", [&, url](menu::item_proxy)
					{
						bottom.is_ytplaylist = true;
						add_url(url, true);
					}).enabled(item.text(2) != "...");
				}
				else if(!bottom.is_ytchan && !bottom.is_bcchan && !is_live && item.text(2).find("[live event scheduled to begin in") != 0)
				{
					m.append("Download sections", [this](menu::item_proxy)
					{
						fm_sections();
					});
				}

				if(item.text(2) == "..." && !bottom.is_ytchan)
				{
					m.append("Select formats", [this](menu::item_proxy) { fm_formats(); }).enabled(false);
					m.append("Select subtitles", [this](menu::item_proxy) { fm_subs(); }).enabled(false);
				}
				else if(bottom.btnfmt_visible())
				{
					m.append("Select formats", [this](menu::item_proxy)
					{
						fm_formats();
					});
					int subcount {0}, selcount {0};
					try
					{
						const auto &jsubs {bottom.vidinfo.at("subtitles")};
						for(auto it {jsubs.begin()}; it != jsubs.end(); it++)
							if(it.key() != "live_chat" && it->is_array() && it->size() && it->front().contains("name"))
								subcount++;
					}
					catch(...) {};
					if(subcount && !bottom.sub_langs.empty())
						selcount = std::ranges::count(bottom.sub_langs, ',') + 1;
					m.append("Select subtitles (" + std::to_string(selcount) + '/' + std::to_string(subcount) + ')', [this](menu::item_proxy)
					{
						fm_subs();
					});
				}

				auto jitem = m.append("View JSON data", [this](menu::item_proxy)
				{
					fm_json();
				});
				jitem.enabled(item.text(2) != "...");
				if(!jitem.enabled())
					vidsel_item = {&m, vidsel_item.pos};				
			}

			if(!bottom.local_file && item.text(2) != "...")
			{
				m.append("Refresh (reacquire data)", [&, url](menu::item_proxy ip)
				{
					vidsel_item = {&m, vidsel_item.pos};
					show_btnfmt(false);
					add_url(url, true, false);
				});
			}

			if(std::find(startable.begin(), startable.end(), item) != startable.end())
				m.append("Do not download", [&](menu::item_proxy)
				{
					item.check(!item.checked());
					if(item.checked())
						lbq.set_queue_cell(item, 3, "skip");
					else lbq.set_queue_cell(item, 3, "queued");
					lbq.refresh_theme();
					taskbar_overall_progress();
				}).checked(item.checked());

			const bool multiple_items = lbq.at(item.pos().cat).size() > 1;
			if(multiple_items || !completed.empty()) m.append_splitter();
			if(!completed.empty())
				m.append("Clear completed", [this, completed](menu::item_proxy)
				{
				completed_to_clear.insert(completed.begin(), completed.end());
			});
			if(multiple_items)
			{
				if(!startable.empty())
				{
					m.append("Start all", [&](menu::item_proxy)
					{
						autostart_next_item = false;
						for(auto item : startable)
						{
							auto url {item.value<lbqval_t>().url};
							process_queue_item(url, queue_action::start);
						}
						autostart_next_item = true;
					});
				}
				if(!stoppable.empty())
				{
					m.append("Stop all", [&](menu::item_proxy)
					{
						cancel_pending_local();
						thr_menu_start_stop = std::thread([&]
						{
							menu_working = true;
							autostart_next_item = false;
							for(auto item : stoppable)
							{
								if(!menu_working) break;
								auto url {item.value<lbqval_t>().url};
								//on_btn_dl(url);
								process_queue_item(url, queue_action::stop);
							}
							if(menu_working)
								api::refresh_window(btndl);
							autostart_next_item = true;
							if(thr_menu_start_stop.joinable())
								thr_menu_start_stop.detach();
						});
					});
				}
				if(completed.size() != lbq.at(item.pos().cat).size())
				{
					const auto cat {lbq.selected().front().cat};
					m.append(cat ? "Remove this playlist" : "Remove all", [this, cat](menu::item_proxy)
					{
						queue_remove_all(cat);
					});
				}
			}
		}
		else
		{
			std::vector<std::wstring> startables, stoppables;
			std::vector<drawerbase::listbox::item_proxy> startables_not_done, skippers;

			for(auto &ip : sel)
			{
				auto item {lbq.at(ip)};
				auto url {item.value<lbqval_t>().url};
				if(bottoms.at(url).started)
					stoppables.push_back(url);
				else if(item.checked())
					skippers.push_back(item);
				else 
				{
					startables.push_back(url);
					if(item.text(3) != "done")
						startables_not_done.push_back(item);
				}
			}

			std::string cmdtext {"Start/stop selected"};
			if(startables.empty())
				cmdtext = "Stop selected";
			if(stoppables.empty())
				cmdtext = "Start selected";

			m.append(cmdtext, [startables, stoppables, this](menu::item_proxy)
			{
				thr_menu_start_stop = std::thread([this, startables, stoppables]
				{
					menu_working = true;
					autostart_next_item = false;
					for(auto url : stoppables)
					{
						if(!menu_working) break;
						process_queue_item(url, queue_action::stop);
					}
					for(auto url : startables)
					{
						if(!menu_working) break;
						process_queue_item(url, queue_action::start);
					}
					if(menu_working)
						api::refresh_window(btndl);
					autostart_next_item = true;
					if(thr_menu_start_stop.joinable())
						thr_menu_start_stop.detach();
				});
			});

			m.append("Remove selected", [this](menu::item_proxy)
			{
				const auto sel {lbq.selected()};
				if(!sel.empty())
				{
					if(sel.size() == lbq.at(sel.front().cat).size() &&
						std::all_of(sel.begin(), sel.end(), [&](const auto &p) { return p.cat == sel.front().cat; }))
						queue_remove_all(sel.front().cat);
					else queue_remove_items(sel);
				}
			});

			m.append("Refresh selected", [&, sel](menu::item_proxy)
			{
				vidsel_item = {&m, sel.front().item};
				for(auto &el : sel)
				{
					auto item {lbq.at(el)};
					auto url {item.value<lbqval_t>().url};
					show_btnfmt(false);
					add_url(url, true);
				}
			});

			if(!skippers.empty() || !startables_not_done.empty())
				m.append_splitter();

			if((startables_not_done.empty() || skippers.empty()) && (!startables_not_done.empty() || !skippers.empty()))
			{
				m.append("Do not download", [skippers, startables_not_done, this](menu::item_proxy)
				{
					bool check {false};
					if(startables_not_done.empty())
						check = true;
					auto &src {check ? skippers : startables_not_done};
					check = !check;
					for(auto item : src)
					{
						lbq.set_queue_cell(item, 3, check ? "skip" : "queued");
						item.check(check);
					}
					lbq.refresh_theme();
					taskbar_overall_progress();
				}).checked(startables_not_done.empty());
			}
			else
			{
				if(!startables_not_done.empty())
				{
					m.append("Do not download", [startables_not_done, this](menu::item_proxy)
					{
						lbq.auto_draw(false);
						for(auto item : startables_not_done)
						{
							lbq.set_queue_cell(item, 3, "skip");
							item.check(true);
						}
						lbq.refresh_theme();
					});
				}

				if(!skippers.empty())
				{
					m.append("Make downloadable", [skippers, this](menu::item_proxy)
					{
						lbq.auto_draw(false);
						for(auto item : skippers)
						{
							lbq.set_queue_cell(item, 3, "queued");
							item.check(false);
						}
						lbq.refresh_theme();
					});
				}

				if(!skippers.empty() && !startables_not_done.empty())
				{
					m.append("Toggle download ability", [startables_not_done, skippers, this](menu::item_proxy)
					{
						lbq.auto_draw(false);
						for(auto item : startables_not_done)
						{
							lbq.set_queue_cell(item, 3, "skip");
							item.check(true);
						}
						for(auto item : skippers)
						{
							lbq.set_queue_cell(item, 3, "queued");
							item.check(false);
						}
						lbq.refresh_theme();
					});
				}
			}
		}

		m.append_splitter();
	}

	if(!sel.empty())
	{
		const auto urls = selected_queue_urls();
		const bool multiple = urls.size() > 1;
		const bool has_local = std::any_of(urls.begin(), urls.end(),
			[this](const auto &url) { return bottoms.contains(url) && bottoms.at(url).local_file; });
		auto open_links = [this](const std::vector<std::wstring> &links, bool channels, size_t missing = 0)
		{
			const auto title = channels ? L"Open channel" : L"Open URL";
			if(links.empty())
			{
				MessageBoxW(hwnd, L"No channel URL is available yet.", title, MB_OK | MB_ICONINFORMATION);
				return;
			}
			if(links.size() > 1 || missing)
			{
				auto prompt = L"Open " + std::to_wstring(links.size()) +
					(channels ? (links.size() == 1 ? L" channel" : L" channels") : L" URLs") +
					L" in your default browser?";
				if(missing) prompt += L"\n\nItems without channel information: " + std::to_wstring(missing);
				if(MessageBoxW(hwnd, prompt.c_str(), title, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
					return;
			}
			size_t failed = 0;
			for(const auto &url : links)
			{
				// Queue files can also contain non-web inputs. Only dispatch browser links.
				if((_wcsnicmp(url.c_str(), L"https://", 8) && _wcsnicmp(url.c_str(), L"http://", 7)) ||
					reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
					++failed;
			}
			if(failed)
			{
				const auto message = L"Could not open " + std::to_wstring(failed) + L" of the selected URLs.";
				MessageBoxW(hwnd, message.c_str(), title, MB_OK | MB_ICONWARNING);
			}
		};
		if(!has_local) m.append(multiple ? "Open URLs" : "Open URL", [open_links, urls](menu::item_proxy)
		{
			open_links(urls, false);
		});
		auto selected_channels = [this, urls]
		{
			queue_channel::selection result;
			for(const auto &url : urls)
			{
				if(!bottoms.contains(url)) continue;
				const auto &bottom = bottoms.at(url);
				// Use the same owner as the Channel column. A playlist's first
				// video's uploader may have nothing to do with the playlist owner.
				const nlohmann::json empty;
				const auto &info = !bottom.queue_info_ready ? empty :
					(bottom.playlist_info.empty() ? bottom.vidinfo : bottom.playlist_info);
				result.add(queue_channel::resolve(info, bottom.is_ytlink, nana::to_utf8(url)));
			}
			return result;
		};
		if(!has_local) m.append(multiple ? "Open channels" : "Open channel", [selected_channels, open_links](menu::item_proxy)
		{
			// Metadata may have arrived while the menu was open.
			const auto channels = selected_channels();
			std::vector<std::wstring> links;
			for(const auto &link : channels.links) links.push_back(queue_columns::wide(link));
			open_links(links, true, channels.missing);
		}).enabled(!selected_channels().links.empty());
		if(!has_local) m.append(multiple ? "Watch channels live..." : "Watch channel live...", [&watch_links, selected_channels](menu::item_proxy)
		{
			watch_links = selected_channels().links;
		}).enabled(!selected_channels().links.empty());
		m.append(has_local ? "Copy path(s) / URL(s)" : (multiple ? "Copy URLs" : "Copy URL"), [this, urls](menu::item_proxy)
		{
			copy_queue_urls(urls);
		});
		m.append_splitter();
	}

	const auto history = removal_history().index();
	if(history.is_object())
	{
		for(bool redo : {false, true})
		{
			const auto &actions = history.at(redo ? "redo" : "undo");
			std::string label = redo ? "Redo" : "Undo";
			if(!actions.empty()) label += " " + actions.back().at("label").get<std::string>();
			m.append(label, [this, redo](menu::item_proxy) { history_request = redo ? 1 : -1; })
				.enabled(!actions.empty() && !thr_queue_remove.joinable());
		}
		m.append_splitter();
	}
	std::error_code backup_error;
	if(fs::exists(queue_store().removed_path(), backup_error))
	{
		m.append("Undo last Remove all", [this](menu::item_proxy)
		{
			restore_removed_items();
		}).enabled(!thr_queue_remove.joinable() && !thr_menu_start_stop.joinable());
		m.append_splitter();
	}

	auto update_inline_widgets = [this]
	{
		lbq.auto_draw(false);
		for(auto cat {0}; cat < lbq.size_categ(); cat++)
			for(auto item : lbq.at(cat))
				item.text(1, '%' + std::to_string(conf.col_site_icon + conf.col_site_text * 2) + item.text(1));
		lbq.auto_draw(true);
		adjust_lbq_headers();
	};

	if(lbq.sort_col() != nana::npos)
		m.append("Restore queue order", [this](menu::item_proxy) { lbq.sort_col(0, false); lbq.unsort(); lbq.mark_rows_dirty(); lbq.refresh_window(); });
	make_columns_menu(m.create_sub_menu(m.append("Extra columns").index()));
	auto m2 {m.create_sub_menu(m.append("Website column").index())};

	m2->append("Favicon", [&](menu::item_proxy)
	{
		conf.col_site_icon = !conf.col_site_icon;
		update_inline_widgets();
	}).checked(conf.col_site_icon);

	m2->append("Text", [&](menu::item_proxy)
	{
		conf.col_site_text = !conf.col_site_text;
		update_inline_widgets();
	}).checked(conf.col_site_text);

	m.append_splitter();
	auto m3 {m.create_sub_menu(m.append("When finished...").index())};

	auto warning_msg = [this](std::string action)
	{
		::widgets::msgbox mbox {*this, title};
		mbox << "The process does not seem to have shutdown privilege, possibly because it's running in a non-administrator "
			"user session. The program will attempt to " << action << ", but it might fail.";
		mbox.icon(MB_ICONEXCLAMATION)();
	};

	m3->append("Shutdown", [&](menu::item_proxy)
	{
		pwr_shutdown = !pwr_shutdown;
		pwr_hibernate = false;
		pwr_sleep = false;
		close_when_finished = false;
		if(pwr_shutdown && !pwr_can_shutdown) warning_msg("shut down the system");
	}).checked(pwr_shutdown);

	m3->append("Hibernate", [&](menu::item_proxy)
	{
		pwr_hibernate = !pwr_hibernate;
		pwr_sleep = false;
		pwr_shutdown = false;
		close_when_finished = false;
		if(pwr_hibernate && !pwr_can_shutdown) warning_msg("initiate hibernation");
	}).checked(pwr_hibernate).enabled(util::pwr_can_hibernate());

	m3->append("Sleep", [&](menu::item_proxy)
	{
		pwr_sleep = !pwr_sleep;
		pwr_hibernate = false;
		pwr_shutdown = false;
		close_when_finished = false;
		if(pwr_sleep && !pwr_can_shutdown) warning_msg("put the system to sleep");
	}).checked(pwr_sleep);

	m3->append("Exit", [&](menu::item_proxy)
	{
		close_when_finished = !close_when_finished;
		pwr_hibernate = false;
		pwr_shutdown = false;
		pwr_sleep = false;
	}).checked(close_when_finished);


	queue_menu_open = true;
	m.popup_await(lbq, x, y);
	queue_menu_open = false;
	vidsel_item.m = nullptr;
	// Allow the queue timer to start downloads while the Live watch dialog is open.
	if(pick_local)
	{
		nana::filebox fb {*this, true};
		fb.title("Select local videos to encode");
		fb.allow_multi_select(true);
		fb.add_filter("Video files", local_encode::extensions);
		auto paths = fb();
		if(!paths.empty()) add_local_files(paths);
	}
	if(!watch_links.empty()) fm_live(watch_links);
	return url_of_item_to_delete;
}


void GUI::queue_remove_all(size_t cat)
{
	if(!thr_queue_remove.joinable())
	{
		const auto count = lbq.at(cat).size();
		if(!count) return;
		const auto prompt = L"Remove " + std::to_wstring(count) +
			(cat ? L" items from this playlist?" : L" items from the main queue?") +
			L"\n\nYou can undo this removal from Queue actions.";
		if(MessageBoxW(hwnd, prompt.c_str(), L"Remove queue items", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
			return;
		std::unordered_set<std::wstring> urls;
		for(auto item : lbq.at(cat)) urls.insert(item.value<lbqval_t>().url);
		if(!record_removal(cat ? "Remove playlist" : "Remove all", urls)) return;
		bottoms.show(L"");
		qurl.clear();
		l_url.update_caption();
		auto *pfm {fm_alert("Shutting down active yt-dlp instances", "Please wait...", false).release()};
		activate();
		thr_queue_remove = std::thread([this, cat, pfm]
		{
			if(active_info_threads || bottoms.joinable_dl_threads())
			{
				pfm->show();
				PostMessage(hwnd, WM_REFRESH, reinterpret_cast<WPARAM>(pfm->handle()), 0);
				subclass::eat_mouse = true;
			}
			for(auto &item : lbq.at(cat))
			{
				auto url {item.value<lbqval_t>().url};
				auto &bottom {bottoms.at(url)};
				bottom.working_info = false;
				bottom.working = false;
			}
			lbq.auto_draw(false);
			auto item {lbq.at(cat).begin()};
			while(item != lbq.at(cat).end() && !g_exiting)
			{
				auto url {item.value<lbqval_t>().url};
				auto &bottom {bottoms.at(url)};
				if(bottom.timer_proc.started())
					bottom.timer_proc.stop();

				if(bottom.info_thread.joinable())
				{
					bottom.info_thread.join();
				}
				if(bottom.dl_thread.joinable())
				{
					//fm_alert_text.caption(url);
					bottom.dl_thread.join();
				}
				item = lbq.listbox::erase(item);
				bottoms.erase(url);
				outbox.erase(url);
			}
			if(cat)
			{
				lbq.erase(cat);
				if(lbq.at(cat - 1).size())
					lbq_url_to_select = lbq.at(cat - 1).back().value<lbqval_t>();
			}
			else
			{
				auto vis {lbq.visibles()};
				if(!vis.empty())
					lbq_url_to_select = lbq.at(vis.front().cat).at(0).value<lbqval_t>();
			}
			adjust_lbq_headers();
			lbq.auto_draw(true);
			queue_save();
			pfm->close();
			std::default_delete<themed_form>(pfm);
			subclass::eat_mouse = false;
			if(thr_queue_remove.joinable())
				thr_queue_remove.detach();
		});
	}
}


nlohmann::json GUI::snapshot_queue_entries(const std::unordered_set<std::wstring> &urls)
{
	using nlohmann::json;
	const auto store = queue_store();
	json entries = json::array();
	for(size_t cat = 0; cat < lbq.size_categ(); ++cat)
		for(auto item : lbq.at(cat))
		{
			const auto wide = item.value<lbqval_t>().url;
			if(!urls.contains(wide)) continue;
			const auto url = nana::to_utf8(wide);
			qline_t columns;
			for(size_t i = 0; i < columns.size(); ++i) columns[i] = item.text(i+1);
			columns.back() = item.value<lbqval_t>().last_archive;
			json data;
			auto &bottom = bottoms.at(wide);
			if(!bottom.started && !bottom.info_thread.joinable() && !bottom.dl_thread.joinable())
				bottom.to_json(data, true);
			else if(store.has_data(url))
			{
				data = store.read_data(url);
				if(!data.is_object()) throw std::runtime_error("Unreadable cached item");
			}
			if(data.is_object())
				data["columns"] = {{"website", columns[0]}, {"title", columns[1]}, {"status", columns[2]},
					{"eta", columns[3]}, {"format", columns[4]}, {"format_note", columns[5]}, {"ext", columns[6]}, {"fsize", columns[7]}};
			entries.push_back({{"url", url}, {"category", cat ? lbq.at(cat).text() : ""},
				{"category_index", cat}, {"position", item.pos().item}, {"columns", columns}, {"data", std::move(data)}});
		}
	return entries;
}


bool GUI::record_removal(const std::string &label, const std::unordered_set<std::wstring> &urls)
{
	try
	{
		auto entries = snapshot_queue_entries(urls);
		if(entries.size() == urls.size() && removal_history().record(label, entries))
		{
			history_request = 0;
			history_dirty = true;
			for(const auto &url : urls) restored_completed.erase(url);
			return true;
		}
	}
	catch(const std::exception &e) { queue_storage::report(infopath, e.what()); }
	MessageBoxW(hwnd, L"Could not save the undo history. The queue has been kept.", L"Queue history", MB_OK | MB_ICONERROR);
	return false;
}


void GUI::record_additions(const nlohmann::json &entries)
{
	if(entries.empty()) return;
	history_request = 0;
	if(!removal_history().record(entries.size() == 1 ? "Add URL" : "Add URLs", entries, true))
		queue_write_failed = true;
	history_dirty = true;
	if(queue_loaded) refresh_history_controls();
}


void GUI::apply_history_preview(queue_storage::history::preview_type preview)
{
	history_dirty = false;
	for(size_t side = 0; side < history_titles.size(); ++side)
	{
		auto &entry = preview[side];
		auto &titles = history_titles[side];
		titles = std::move(entry.titles);
		history_erases[side] = entry.erases;
		if(entry.erases && !titles.empty())
		{
			std::unordered_map<std::string, std::string *> targets;
			for(auto &[url, title] : titles) targets.emplace(url, &title);
			for(size_t c = 0; c < lbq.size_categ(); ++c)
				for(auto row : lbq.at(c))
				{
					auto it = targets.find(nana::to_utf8(row.value<lbqval_t>().url));
					if(it != targets.end() && row.text(2) != "...") *it->second = row.text(2);
				}
		}
		(side ? redo_button : undo_button).enabled(entry.available);
		show_history_preview(side);
	}
}


void GUI::show_history_preview(size_t side)
{
	auto &button = side ? redo_button : undo_button;
	auto &preview = side ? redo_preview : undo_preview;
	const auto &titles = history_titles[side];
	std::wstring summary, tooltip;
	if(!titles.empty())
	{
		const std::wstring verb = history_erases[side] ? (side ? L"Remove again: " : L"Remove: ") : (side ? L"Add again: " : L"Restore: ");
		const std::wstring suffix = titles.size() > 1 ? L" + " + std::to_wstring(titles.size()-1) + L" more" : L"";
		for(const auto &[url, title] : titles)
		{
			auto display = history_preview::decode(title.empty() || title == "..." || title == "---" ? url : title);
			if(tooltip.empty())
			{
				nana::paint::graphics g {{1, 1}};
				g.typeface(preview.typeface());
				summary = history_preview::caption(verb, display, suffix, preview.size().width,
					[&](const std::wstring &text) { return g.text_extent_size(text).width; });
			}
			else tooltip += L'\n';
			tooltip += display;
		}
	}
	preview.caption(summary);
	const auto tip = history_preview::tooltip(tooltip);
	button.tooltip(tip);
	preview.tooltip(tip);
}


void GUI::apply_removal_history()
{
	if(!history_request || !queue_loaded || queue_menu_open || clearing_completed ||
		thr_queue_remove.joinable() || thr_menu_start_stop.joinable()) return;
	std::unique_lock access {queue_access::mutex, std::try_to_lock};
	if(!access.owns_lock()) return;
	const bool redo = history_request > 0;
	history_request = 0;
	const auto history = removal_history();
	auto state = history.index();
	try
	{
		const auto &actions = state.at(redo ? "redo" : "undo");
		if(actions.empty()) return;
		const auto &action = actions.back();
		auto entries = history.entries(action);
		if(!entries.is_array()) throw std::runtime_error("Invalid queue history snapshot");
		std::vector<std::string> restored;
		const bool addition = action.value("addition", false);
		if(redo != addition)
		{
			std::unordered_set<std::wstring> targets;
			auto keys = nlohmann::json::array();
			if(action.contains("restored")) keys = action.at("restored");
			else for(const auto &entry : entries) keys.push_back(entry.at("url"));
			for(const auto &str : keys)
			{
				auto url = nana::to_wstring(str.get<std::string>());
				if(lbq.item_from_value(url) == lbq.empty_item) continue;
				auto &bottom = bottoms.at(url);
				if(bottom.started)
				{
					MessageBoxW(hwnd, L"Stop this download before removing it from the queue.", L"Queue history", MB_OK);
					return;
				}
				for(auto thread : {&bottom.info_thread, &bottom.dl_thread})
					if(thread->joinable() && WaitForSingleObject(thread->native_handle(), 0) != WAIT_OBJECT_0)
					{
						if(thread == &bottom.info_thread) bottom.working_info = false;
						history_request = redo ? 1 : -1;
						return;
					}
				targets.insert(std::move(url));
			}
			if(!targets.empty())
			{
				auto latest = snapshot_queue_entries(targets);
				if(!history.update_snapshot(action, latest)) throw std::runtime_error("Could not save queue items");
				erase_history_rows(targets);
			}
			else if(!history.update_snapshot(action, nlohmann::json::array()))
				throw std::runtime_error("Could not save empty queue action");
		}
		else
		{
			const auto store = queue_store();
			for(const auto &entry : entries)
			{
				const auto url = entry.at("url").get<std::string>();
				const auto wide = nana::to_wstring(url);
				if(lbq.item_from_value(wide) != lbq.empty_item) continue;
				qline_t cols {};
				const auto &saved = entry.at("columns");
				for(size_t i = 0; i < std::min(cols.size(), saved.size()); ++i) cols[i] = saved.at(i).get<std::string>();
				const auto &data = entry.at("data");
				const bool done = cols[2] == "done" || store.is_done(url);
				if(done && !store.mark_done(url)) throw std::runtime_error("Could not save completion record");
				if(data.is_object() && !store.save_data(url, data)) throw std::runtime_error("Could not restore cached data");
				const auto name = entry.at("category").get<std::string>();
				size_t cat = 0;
				if(entry.at("category_index").get<size_t>() != 0)
				{
					for(size_t i = 1; i < lbq.size_categ(); ++i)
						if(lbq.at(i).text() == name) { cat = i; break; }
					if(!cat)
					{
						auto index = entry.at("category_index").get<size_t>();
						auto category = index < lbq.size_categ() ? lbq.insert(lbq.at(index), name) : lbq.append(name);
						category.inline_factory(1, nana::pat::make_factory<inline_widget>());
						cat = category.position();
					}
				}
				auto pos = std::min(entry.at("position").get<size_t>(), lbq.at(cat).size());
				auto number = std::to_string(pos + 1);
				if(pos == lbq.at(cat).size()) lbq.at(cat).append({number});
				else lbq.insert_item(nana::listbox::index_pair {cat, pos}, number);
				auto item = lbq.at(cat).at(pos);
				item.value(lbqval_t {wide, nullptr});
				auto &bottom = bottoms.add(wide);
				if(data.is_object()) bottom.from_json(data);
				bottom.queue_info_ready = !bottom.vidinfo.empty() || !bottom.playlist_info.empty();
				const auto &info = bottom.playlist_info.empty() ? bottom.vidinfo : bottom.playlist_info;
				if(cols[8].empty() || cols[8] == "---") cols[8] = queue_columns::channel(info);
				if(cols[9].empty() || cols[9] == "---") cols[9] = queue_columns::upload_date(info);
				if(cols[10].empty()) cols[10] = "---";
				if(cols[11].empty()) cols[11] = bottom.is_playlist() ? "---" : queue_archive::metadata(info);
				if(done) cols[2] = "done";
				else if(cols[2] != "skip" && cols[2] != "error" && !cols[2].starts_with("stopped")) cols[2] = "queued";
				for(size_t i = 0; i < cols.size(); ++i) lbq.set_queue_cell(item, i + 1, cols[i]);
				item.check(cols[2] == "skip");
				item.fgcolor(item.checked() ? ::widgets::theme::list_check_highlight_fg : lbq.fgcolor());
				if(done) restored_completed.insert(wide);
				else if(!bottom.queue_info_ready) add_url(wide, true, false, cat, true);
				restored.push_back(url);
			}
			for(size_t cat = 0; cat < lbq.size_categ(); ++cat)
			{
				size_t n = 0;
				for(auto item : lbq.at(cat)) item.text(0, std::to_string(++n));
			}
			if(lbq.selected().empty() && !restored.empty()) lbq.item_from_value(nana::to_wstring(restored.front())).select(true);
			adjust_lbq_headers();
		}
		history_dirty = true;
		if(!queue_save() || !history.advance(state, redo, restored)) throw std::runtime_error("Could not save history position");
	}
	catch(const std::exception &e)
	{
		queue_storage::report(infopath.parent_path() / "queue_history", e.what());
		queue_write_failed = true;
		MessageBoxW(hwnd, L"The queue history operation could not be completed.", L"Queue history", MB_OK | MB_ICONERROR);
	}
}


void GUI::restore_removed_items()
{
	if(thr_queue_remove.joinable() || thr_menu_start_stop.joinable()) return;
	const auto store = queue_store();
	const auto snapshot = store.removed_items();
	if(!snapshot.is_object())
	{
		MessageBoxW(hwnd, L"Could not read the saved queue.", L"Restore queue", MB_OK | MB_ICONERROR);
		return;
	}
	const auto name = snapshot.at("category").get<std::string>();
	size_t cat = 0;
	for(const auto &entry : snapshot.at("entries"))
	{
		const auto url = entry.at("url").get<std::string>();
		const auto wide = nana::to_wstring(url);
		if(lbq.item_from_value(wide) != lbq.empty_item || store.is_done(url)) continue;
		if(entry.contains("data") && !store.has_data(url) && !store.save_data(url, entry.at("data")))
		{
			queue_save();
			MessageBoxW(hwnd, L"Could not restore all items. The undo backup has been kept.", L"Restore queue", MB_OK | MB_ICONERROR);
			return;
		}
		if(!name.empty() && !cat)
		{
			for(size_t i = 1; i < lbq.size_categ(); ++i)
				if(lbq.at(i).text() == name) { cat = i; break; }
			if(!cat)
			{
				auto category = lbq.append(name);
				category.inline_factory(1, nana::pat::make_factory<inline_widget>());
				cat = category.position();
			}
		}
		add_url(wide, false, false, cat, true);
	}
	if(queue_save())
	{
		std::error_code ec;
		fs::remove(store.removed_path(), ec);
		if(ec) queue_write_failed = true;
	}
	adjust_lbq_headers();
}


void GUI::clear_completed_items()
{
	if(completed_to_clear.empty() || thr_queue_remove.joinable() || thr_menu_start_stop.joinable() || clearing_completed || queue_menu_open)
		return;
	std::unique_lock access {queue_access::mutex, std::try_to_lock};
	if(!access.owns_lock()) return;

	// A worker may still be starting, waiting on yt-dlp, or finishing. Never
	// join a running thread on the UI thread: it may need to send a UI message.
	auto running = [](std::thread &thread)
	{
		return thread.joinable() && WaitForSingleObject(thread.native_handle(), 0) != WAIT_OBJECT_0;
	};
	std::unordered_set<std::wstring> requests;
	for(auto it = completed_to_clear.begin(); it != completed_to_clear.end();)
	{
		const auto item = lbq.item_from_value(*it);
		if(item != lbq.empty_item && item.text(3) == "done")
		{
			auto &bottom = bottoms.at(*it);
			if(running(bottom.info_thread) || running(bottom.dl_thread))
			{
				++it;
				continue;
			}
			requests.insert(*it);
		}
		it = completed_to_clear.erase(it);
	}
	if(!completed_to_clear.empty())
	{
		completed_to_clear.insert(requests.begin(), requests.end());
		return;
	}
	if(requests.empty() || !record_removal("Clear completed", requests)) return;
	erase_history_rows(requests);
}


void GUI::erase_history_rows(const std::unordered_set<std::wstring> &requests)
{
	clearing_completed = true;
	std::wstring survivor;
	for(size_t cat = 0; cat < lbq.size_categ(); ++cat)
		for(auto item : lbq.at(cat))
		{
			const auto url = item.value<lbqval_t>().url;
			if(!requests.contains(url))
				if(survivor.empty() || url == qurl) survivor = url;
		}
	lbq.auto_draw(false);
	bottoms.show(survivor);
	outbox.current(survivor);
	last_selected.clear();
	drag_url.clear();
	for(const auto &url : requests)
	{
		auto item = lbq.item_from_value(url);
		if(item == lbq.empty_item) continue;
		restored_completed.erase(url);
		auto &bottom = bottoms.at(url);
		if(bottom.timer_proc.started()) bottom.timer_proc.stop();
		if(bottom.info_thread.joinable()) bottom.info_thread.join();
		if(bottom.dl_thread.joinable()) bottom.dl_thread.join();
		lbq.erase(item);
		bottoms.erase(url);
		outbox.erase(url);
	}
	for(size_t cat = lbq.size_categ(); cat-- > 0;)
	{
		if(cat && !lbq.size_item(cat)) lbq.erase(cat);
		else
		{
			size_t index = 0;
			for(auto item : lbq.at(cat)) item.text(0, std::to_string(++index));
		}
	}
	clearing_completed = false;
	if(!survivor.empty())
	{
		last_selected = survivor;
		lbq.item_from_value(survivor).select(true);
	}
	taskbar_overall_progress();
	adjust_lbq_headers();
	lbq.auto_draw(true);
	queue_save();
}


void GUI::queue_remove_items(const nana::listbox::index_pairs &items)
{
	using namespace nana;

	if(!thr_queue_remove.joinable())
	{
		std::unordered_set<std::wstring> targets;
		for(const auto &pos : items) targets.insert(lbq.at(pos).value<lbqval_t>().url);
		if(!record_removal("Remove selected", targets)) return;
		std::wstring val;
		for(size_t cat = 0; cat < lbq.size_categ(); ++cat)
			for(auto item : lbq.at(cat))
			{
				const auto url = item.value<lbqval_t>().url;
				if(!targets.contains(url) && (val.empty() || url == qurl)) val = url;
			}
		menu_working = true;
		bottoms.show(to_wstring(val));
		qurl = to_wstring(val);
		l_url.update_caption();

		std::vector<std::wstring> sel_urls;

		for(auto ip : items)
			sel_urls.push_back(lbq.at(ip).value<lbqval_t>().url);

		lbq.auto_draw(false);
		lbq.force_no_thread_safe_ops(true);

		auto *pfm {fm_alert("Shutting down active yt-dlp instances", "Please wait...", false).release()};
		activate();

		thr_queue_remove = std::thread([this, pfm, sel_urls, val]
		{
			if(active_info_threads || bottoms.joinable_dl_threads())
			{
				pfm->show();
				PostMessage(hwnd, WM_REFRESH, reinterpret_cast<WPARAM>(pfm->handle()), 0);
				subclass::eat_mouse = true;
			}

			for(const auto &url : sel_urls)
			{
				auto &bottom {bottoms.at(url)};
				bottom.working_info = false;
				bottom.working = false;
			}

			for(const auto &url : sel_urls)
			{
				auto &bottom {bottoms.at(url)};
				if(bottom.timer_proc.started())
					bottom.timer_proc.stop();
				if(bottom.info_thread.joinable())
				{
					bottom.info_thread.join();
				}
				if(bottom.dl_thread.joinable())
					bottom.dl_thread.join();
				auto item {lbq.item_from_value(url)};
				if(item != lbq.empty_item)
					lbq.erase(item);
				bottoms.erase(url);
				outbox.erase(url);
			}
			lbq.force_no_thread_safe_ops(false);

			if(lbq.size_categ() > 1)
				for(size_t cat_idx {1}; cat_idx < lbq.size_categ(); cat_idx++)
					if(lbq.at(cat_idx).size() == 0)
						lbq.erase(cat_idx);

			if(!val.empty())
			{
				auto item {lbq.item_from_value(val)};
				if(!item.empty())
				{
					//item.select(true);
					lbq_url_to_select = val;
					auto cat {lbq.at(item.pos().cat)};
					int idx {1};
					for(auto ip : cat)
						ip.text(0, std::to_string(idx++));
				}
			}

			adjust_lbq_headers();
			lbq.auto_draw(true);
			queue_save();
			pfm->close();
			std::default_delete<themed_form>(pfm);
			subclass::eat_mouse = false;
			if(thr_queue_remove.joinable())
				thr_queue_remove.detach();
		});
	}
}


void GUI::make_columns_menu(nana::menu *m)
{
	using namespace nana;

	if(m)
	{
		auto extra = [this, m](const char *label, unsigned col, bool &visible)
		{
			m->append(label, [this, col, &visible](menu::item_proxy ip)
			{
				visible = !visible;
				ip.checked(visible);
				lbq.column_at(col).visible(visible);
				save_queue = true;
			}).checked(visible);
		};
		extra("Channel", 9, conf.col_channel);
		extra("Upload date", 10, conf.col_uploaded);
		extra("Date added", 11, conf.col_added);
		extra("Archive", queue_archive::column, conf.col_archive);
		m->append_splitter();
		m->append("ETA", [this](menu::item_proxy ip)
		{
			conf.col_eta = !conf.col_eta;
			ip.checked(conf.col_eta);
			lbq.auto_draw(false);
			lbq.column_at(4).visible(conf.col_eta);
			adjust_lbq_headers();
			lbq.auto_draw(true);
		}).checked(conf.col_eta);
		
		m->append("Format", [this](menu::item_proxy ip)
		{
			conf.col_format = !conf.col_format;
			ip.checked(conf.col_format);
			lbq.auto_draw(false);
			lbq.column_at(5).visible(conf.col_format);
			adjust_lbq_headers();
			lbq.auto_draw(true);
		}).checked(conf.col_format);

		m->append("Format note", [this](menu::item_proxy ip)
		{
			conf.col_format_note = !conf.col_format_note;
			ip.checked(conf.col_format_note);
			lbq.auto_draw(false);
			lbq.column_at(6).visible(conf.col_format_note);
			adjust_lbq_headers();
			lbq.auto_draw(true);
		}).checked(conf.col_format_note);

		m->append("Ext", [this](menu::item_proxy ip)
		{
			conf.col_ext = !conf.col_ext;
			ip.checked(conf.col_ext);
			lbq.auto_draw(false);
			lbq.column_at(7).visible(conf.col_ext);
			adjust_lbq_headers();
			lbq.auto_draw(true);
		}).checked(conf.col_ext);

		m->append("Filesize", [this](menu::item_proxy ip)
		{
			conf.col_fsize = !conf.col_fsize;
			ip.checked(conf.col_fsize);
			lbq.auto_draw(false);
			lbq.column_at(8).visible(conf.col_fsize);
			adjust_lbq_headers();
			lbq.auto_draw(true);
		}).checked(conf.col_fsize);
	}
}


void GUI::append_startup_row(queue_storage::startup_reader::row row)
{
	const auto &name = conf.unfinished_queue_items.at(row.category).first;
	if(row.category != startup_previous)
	{
		startup_previous = row.category;
		startup_category = 0;
		if(!name.empty())
		{
			auto category = lbq.append(queue_text::display(name));
			category.inline_factory(1, nana::pat::make_factory<inline_widget>());
			startup_category = category.position();
		}
	}
	auto url = nana::to_wstring(row.url);
	auto &bottom = bottoms.add(url);
	// The reader already removed duplicates. Use the appended row directly,
	// avoiding several full scans of the list per URL.
	auto category = lbq.at(startup_category);
	auto number = std::to_string(category.size() + 1);
	const auto date = conf.queue_added_dates.find(row.url);
	category.append({number, "...", "...", "", "...", "...", "...", "...", "...", "...", "...",
		date == conf.queue_added_dates.end() ? "---" : date->second, "---"});
	auto item = category.back();
	item.value(lbqval_t {url, nullptr});
	lbq.set_queue_cell(item, 3, row.completed ? "done" : "queued");
	if(row.completed)
	{
		const auto it = conf.completed_queue_titles.find(row.url);
		lbq.set_row_text(item, {"---", it == conf.completed_queue_titles.end() || it->second.empty() ?
			row.url : queue_text::display(it->second), "", " ", "---", "---", "---", "---", "---", "---"});
	}
	const bool restored = row.data.is_object() && restore_cached_item(bottom, std::move(row.data), row.completed, &item);
	const auto saved = conf.queue_archives.find(row.url);
	if(bottom.local_file || bottom.is_playlist() || bottom.is_ytchan || bottom.is_yttab)
		lbq.set_queue_cell(item, queue_archive::column, "---");
	else if(saved != conf.queue_archives.end() && queue_archive::lookup(saved->second))
		lbq.set_queue_cell(item, queue_archive::column, saved->second);
	else if(!restored)
		lbq.set_queue_cell(item, queue_archive::column, queue_archive::key(row.url).empty() ? "---" : "Unchecked");
	if(bottom.local_file)
	{
		if(!restored) describe_local(bottom);
		return;
	}
	if(restored || row.completed)
		request_favicon(url);
	else
	{
		bottom.startup_missing_info = true;
		startup_missing.push_back(std::move(url));
	}
}


void GUI::start_missing_items()
{
	// Start only as many yt-dlp workers as can actually run. A manual refresh,
	// deletion or removal followed by re-adding a URL invalidates its old request.
	if(startup_missing.empty() || queue_menu_open || thr_menu_start_stop.joinable()) return;
	const auto limit = std::max(1u, conf.max_data_threads);
	while(!startup_missing.empty() && total_info_threads.load() < int(limit))
	{
		auto url = std::move(startup_missing.front());
		startup_missing.pop_front();
		if(!bottoms.contains(url)) continue;
		auto &bottom = bottoms.at(url);
		if(!bottom.startup_missing_info || bottom.info_thread.joinable() || bottom.started || bottom.queue_info_ready)
			continue;
		add_url(url, true, false);
	}
}


void GUI::init_qitems()
{
	if(!fn_write_conf || queue_loaded) return;
	try
	{
		if(!startup_started)
		{
			startup_started = true;
			for(const auto &group : conf.unfinished_queue_items) startup_total += group.second.size();
			if(startup_total) prog.caption("Restoring queue...");
			startup.start(infopath, conf.unfinished_queue_items, conf.completed_queue_titles, conf.cb_keep_done);
			return;
		}
		bool drawing_suspended = false;
		const auto count = startup.drain([&](queue_storage::startup_reader::row row)
		{
			if(!drawing_suspended)
			{
				lbq.auto_draw(false);
				drawing_suspended = true;
			}
			append_startup_row(std::move(row));
		});
		if(count)
		{
			lbq.auto_draw(true);
			prog.caption("Restoring queue " + std::to_string(lbq.item_count()) + " / " + std::to_string(startup_total));
		}
		if(!startup.finish()) return;
	}
	catch(const std::exception &e)
	{
		// Never overwrite the saved queue with a partial list.
		t_load_qitem_data.stop();
		startup.cancel();
		lbq.auto_draw(true);
		MessageBoxW(hwnd, nana::to_wstring(std::string("Could not restore the queue. The saved list has been kept.\n") +
			e.what()).c_str(), L"Queue recovery", MB_OK | MB_ICONERROR);
		PostMessage(hwnd, WM_CLOSE, 0, 0);
		return;
	}
	t_load_qitem_data.stop();
	if(startup.write_failed) queue_write_failed = true;
	if(startup_total) prog.caption("");
	items_initialized = true;
	lbq.mark_rows_dirty();
	lbq.refresh_queue_rows();
	adjust_lbq_headers();
	for(size_t c = 0; c < lbq.size_categ(); ++c)
		if(lbq.at(c).size())
		{
			lbq.at(c).at(0).select(true);
			break;
		}
	apply_history_preview(std::move(startup.preview));
	queue_loaded = true;
	RegisterDragDrop(hwnd, this);
	if(startup.omitted) queue_save();
	queue_autostart_pending = conf.cb_queue_autostart && lbq.item_count();
	start_missing_items();
	if(!conf.url_passed_as_arg.empty()) add_url(conf.url_passed_as_arg);
	for(const auto &url : startup_arguments) add_url(url);
	startup_arguments.clear();
}


bool GUI::queue_save()
{
	if(std::this_thread::get_id() != main_thread_id)
	{
		save_queue = true;
		return true;
	}
	lbq.mark_rows_dirty();
	if(!queue_loaded || !fn_write_conf)
		return true;

	conf.column_order.clear();
	conf.column_widths.clear();
	for(size_t i = 0; i < lbq.column_size(); ++i)
	{
		conf.column_order.push_back(static_cast<unsigned>(lbq.column_at(i, true).position(false)));
		conf.column_widths.push_back(MulDiv(lbq.column_at(i).width(), 96, nana::API::screen_dpi(true)));
	}
	conf.queue_added_dates.clear();
	conf.queue_archives.clear();
	conf.completed_queue_titles.clear();
	conf.unfinished_queue_items.clear();

	for(size_t cat {0}; cat < lbq.size_categ(); cat++)
	{
		auto icat {lbq.at(cat)};
		std::vector<std::string> urls;
		for(auto item : icat)
		{
			const auto status {item.text(3)};
			if(queue_storage::save_row(status, conf.cb_keep_done))
			{
				auto url = nana::to_utf8(item.value<lbqval_t>().url);
				if(status == "done") conf.completed_queue_titles[url] = queue_text::storage(item.text(2));
				const auto &archive = item.value<lbqval_t>().last_archive;
				if(archive != "Unchecked" && queue_archive::lookup(archive)) conf.queue_archives[url] = archive;
				auto date = item.text(11);
				if(!date.empty() && date != "---") conf.queue_added_dates[url] = date;
				urls.push_back(std::move(url));
			}
		}
		if(!urls.empty())
			conf.unfinished_queue_items.emplace_back(queue_text::storage(icat.text()), std::move(urls));
	}
	if(fn_write_conf())
		return true;

	queue_write_failed = true;
	return false;
}


void GUI::queue_save_item(gui_bottom &bottom, const qline_t &columns, bool include_output)
{
	if(bottom.vidinfo.empty() && bottom.playlist_info.empty())
		return;

	try
	{
		nlohmann::json data;
		bottom.to_json(data, include_output);
		const auto &status {columns[2]};
		const bool idle {status == "skip" || status == "error" || status.starts_with("stopped")};
		data["columns"] = {
			{"website", columns[0]}, {"title", columns[1]}, {"status", idle ? status : "queued"},
			{"eta", idle ? columns[3] : "---"}, {"format", columns[4]},
			{"format_note", columns[5]}, {"ext", columns[6]}, {"fsize", columns[7]}
		};
		if(!queue_store().save_data(nana::to_utf8(bottom.url), std::move(data)))
			queue_write_failed = true;
	}
	catch(const std::exception &e)
	{
		queue_storage::report(infopath.parent_path() / "unfinished_qitems", e.what());
		queue_write_failed = true;
	}
}


bool GUI::queue_save_data()
{
	if(!queue_loaded) return true;
	for(size_t cat {0}; cat < lbq.size_categ(); cat++)
		for(auto item : lbq.at(cat))
		{
			const auto status {item.text(3)};
			if(!queue_storage::save_row(status, conf.cb_keep_done))
				continue;
			auto &bottom {bottoms.at(item.value<lbqval_t>())};
			if(bottom.queue_info_ready && !bottom.started && !bottom.dl_thread.joinable())
				queue_save_item(bottom, {item.text(1), item.text(2), status, item.text(4),
					item.text(5), item.text(6), item.text(7), item.text(8)}, true);
		}
	return queue_save();
}


void GUI::queue_remove_item(std::wstring url, bool save)
{
	if(!thr_queue_remove.joinable())
	{
		auto item {lbq.item_from_value(url)};
		const auto cat {item.pos().cat};
		if(item != lbq.empty_item)
		{
			if(!record_removal("Remove item", {url})) return;
			auto &bottom {bottoms.at(url)};
			if(lbq.at(cat).size() > 1)
				for(auto it {item}; it != lbq.at(cat).end(); it++)
				{
					const auto stridx {std::to_string(std::stoi(it.text(0)) - 1)};
					it.text(0, stridx);
				}

			if(bottom.timer_proc.started())
				bottom.timer_proc.stop();

			thr_queue_remove = std::thread([this, cat, url, save, &bottom, item]
			{
				if(bottom.info_thread.joinable())
				{
					bottom.working_info = false;
					bottom.info_thread.join();
				}
				if(bottom.dl_thread.joinable())
				{
					bottom.working = false;
					bottom.dl_thread.join();
					if(!bottom.local_file && !qurl.empty() && bottoms.contains(qurl) && !bottoms.at(qurl).local_file)
						on_btn_dl(qurl);
				}

				auto prev_idx {std::stoi(item.text(0)) - 1};
				auto next_item {lbq.erase(item)};
				PostMessage(hwnd, WM_REFRESH, reinterpret_cast<WPARAM>(lbq.handle()), 0);
				taskbar_overall_progress();
				adjust_lbq_headers();
				if(next_item != lbq.at(cat).end())
					SendMessage(hwnd, WM_LBQ_SELECT_EX, reinterpret_cast<WPARAM>(&next_item), false);
				else if(lbq.at(cat).size() != 0)
				{
					auto item {lbq.at(cat).at(prev_idx > -1 ? prev_idx : 0)};
					SendMessage(hwnd, WM_LBQ_SELECT_EX, reinterpret_cast<WPARAM>(&item), false);
				}
				else if(cat && lbq.at(cat - 1).size() != 0)
				{
					auto item {lbq.at(cat - 1).back()};
					SendMessage(hwnd, WM_LBQ_SELECT_EX, reinterpret_cast<WPARAM>(&item), true);
				}
				else
				{
					if(lbq_erase_url_to_select.empty())
					{
						bottoms.show(L"");
						qurl.clear();
						l_url.update_caption();
					}
					else
					{
						qurl = lbq_erase_url_to_select;
						l_url.update_caption();
						lbq_erase_url_to_select.clear();
					}
				}
				bottoms.erase(url);
				outbox.erase(url);
				if(cat && !lbq.at(cat).size())
					lbq.erase(cat);
				if(!conf.common_dl_options)
				{
					auto sel {lbq.selected()};
					if(!sel.empty())
					{
						gpopt.caption("Download options for queue item #" + lbq.at(sel.front()).text(0));
						PostMessage(hwnd, WM_REFRESH, reinterpret_cast<WPARAM>(gpopt.handle()), 0);
					}
					else
					{
						gpopt.caption("Download options");
						show_btncopy(false);
						show_btnfmt(false);
					}
				}
				if(save) queue_save();

				if(thr_queue_remove.joinable())
					thr_queue_remove.detach();
			});
		}
	}
}