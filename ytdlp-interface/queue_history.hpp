#pragma once
#include "queue_storage.hpp"
#include <array>

namespace queue_storage
{
	class history
	{
		fs::path dir;
		fs::path index_path() const { return dir / "index.json"; }
		fs::path snapshot_path(std::uint64_t id) const { return dir / (std::to_string(id) + ".json"); }

	public:
		explicit history(fs::path dir) : dir(std::move(dir)) {}

		json index() const
		{
			std::error_code ec;
			if(!fs::exists(index_path(), ec) && !ec)
				return {{"undo", json::array()}, {"redo", json::array()}, {"next", 1u}};
			auto data = read_json(index_path());
			if(!data.is_object() || !data.contains("next") || !data["next"].is_number_unsigned()) return {};
			for(auto side : {"undo", "redo"})
			{
				if(!data.contains(side) || !data[side].is_array()) return {};
				for(const auto &action : data[side])
					if(!action.contains("id") || !action["id"].is_number_unsigned() ||
						!action.contains("label") || !action["label"].is_string()) return {};
			}
			return data;
		}

		bool record(const std::string &label, const json &entries, bool addition = false) const
		{
			auto state = index();
			if(!state.is_object()) return report(index_path(), "Invalid undo history");
			std::error_code ec;
			fs::create_directories(dir, ec);
			if(ec) return report(dir, ec.message());
			auto id = state["next"].get<std::uint64_t>();
			if(!write_json(snapshot_path(id), entries, -1, true)) return false;
			auto discard = std::move(state["redo"]);
			state["redo"] = json::array();
			auto &undo = state["undo"];
			undo.push_back({{"id", id}, {"label", label}, {"addition", addition}});
			if(undo.size() > 20)
			{
				discard.push_back(undo.front());
				undo.erase(undo.begin());
			}
			state["next"] = id + 1;
			if(!write_json(index_path(), state)) return false;
			for(const auto &action : discard)
				fs::remove(snapshot_path(action.at("id").get<std::uint64_t>()), ec);
			return true;
		}

		json entries(const json &action) const
		{
			return unpack_item(read_json(snapshot_path(action.at("id").get<std::uint64_t>())));
		}

		struct preview_entry
		{
			bool available {false}, erases {false};
			std::vector<std::pair<std::string, std::string>> titles;
		};
		using preview_type = std::array<preview_entry, 2>;

		// History snapshots may contain the full metadata of many deleted items.
		// Hand only the preview strings back to the UI.
		preview_type preview() const
		{
			preview_type result {};
			try
			{
				const auto state = index();
				if(!state.is_object()) return result;
				for(size_t side = 0; side < result.size(); ++side)
				{
					const auto &stack = state.at(side ? "redo" : "undo");
					if(stack.empty()) continue;
					auto &out = result[side];
					const auto &action = stack.back();
					out.erases = (side == 1) != action.value("addition", false);
					auto rows = entries(action);
					if(!rows.is_array()) continue;
					std::unordered_set<std::string> subset;
					const bool filtered = out.erases && action.contains("restored");
					if(filtered) subset = action.at("restored").get<std::unordered_set<std::string>>();
					for(const auto &entry : rows)
					{
						auto url = entry.at("url").get<std::string>();
						if(filtered && !subset.contains(url)) continue;
						out.titles.emplace_back(std::move(url), entry.at("columns").at(1).get<std::string>());
					}
					out.available = true;
				}
			}
			catch(const json::exception &) { return {}; }
			return result;
		}

		bool update_snapshot(const json &action, const json &entries) const
		{
			return write_json(snapshot_path(action.at("id").get<std::uint64_t>()), entries, -1, true);
		}

		bool advance(json state, bool redo, const std::vector<std::string> &restored) const
		{
			auto &source = state[redo ? "redo" : "undo"];
			auto action = source.back();
			source.erase(source.end()-1);
			if(redo == action.value("addition", false)) action["restored"] = restored;
			state[redo ? "undo" : "redo"].push_back(std::move(action));
			return write_json(index_path(), state);
		}
	};
}
