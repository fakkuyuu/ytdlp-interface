#pragma once

#include <nana/gui/widgets/listbox.hpp>
#include <algorithm>
#include <vector>

namespace queue_drag
{
	// Source is an absolute item position. The pointer hit test returns a display position.
	template<class Value, class SetCell>
	bool move(nana::listbox &list, nana::listbox::index_pair source,
		nana::listbox::index_pair target, SetCell set_cell)
	{
		if(source.empty() || target.empty() || source.is_category() || target.is_category() ||
			source.cat != target.cat) return false;
		auto cat = list.at(source.cat);
		if(source.item >= cat.size() || target.item >= cat.size()) return false;
		auto from = cat.index_cast(source.item, false);
		if(from == target.item) return false;
		const bool sorted = list.sort_col() != nana::npos;
		auto first = sorted ? 0u : (std::min)(from, target.item);
		auto end = sorted ? cat.size() : (std::max)(from, target.item) + 1;
		struct row
		{
			Value value;
			std::vector<std::string> cells;
			bool checked;
		};
		std::vector<row> rows;
		rows.reserve(end - first);
		for(auto i = first; i < end; ++i)
		{
			auto item = cat.at(cat.index_cast(i, true));
			auto &r = rows.emplace_back(row{item.template value<Value>(), {}, item.checked()});
			for(size_t col = 1; col < list.column_size(); ++col) r.cells.push_back(item.text(col));
		}
		auto src = rows.begin() + (from - first), dst = rows.begin() + (target.item - first);
		if(src < dst) std::rotate(src, src + 1, dst + 1);
		else std::rotate(dst, src, src + 1);
		list.avoid_drawing([&] {
			// Nana's unsort keeps the last display permutation. Reset it to queue order first.
			if(sorted) { list.sort_col(0, false); list.unsort(); }
			cat.at(source.item).select(false);
			for(size_t i = 0; i < rows.size(); ++i)
			{
				auto item = cat.at(first + i);
				auto &r = rows[i];
				item.value(std::move(r.value));
				for(size_t col = 0; col < r.cells.size(); ++col)
					set_cell(item, col + 1, std::move(r.cells[col]));
				item.check(r.checked);
			}
			cat.at(target.item).select(true);
		});
		return true;
	}
}
