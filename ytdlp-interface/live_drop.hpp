#pragma once
#include "live_watch.hpp"

namespace live_watch
{
	// A drag may contain a URL list or a URL followed by the browser's title.
	// Keep the same URL validation and canonicalization as the Add button.
	inline std::vector<std::string> dropped_channels(std::string_view text)
	{
		queue_channel::selection links;
		while(!text.empty())
		{
			const auto end = text.find_first_of("\r\n");
			const auto line = text.substr(0, end);
			if(line.size() <= 2048) links.add(normalize(std::string(line)));
			if(end == text.npos) break;
			text.remove_prefix(end + 1);
		}
		return std::move(links.links);
	}
}

#ifdef _WIN32
#include <windows.h>
#include <ole2.h>

namespace live_watch
{
	// Read the browser's OLE object directly. Never use the queue's temporary
	// clipboard or synthesize clicks on controls in the parent window.
	class channel_drop final : public IDropTarget
	{
	public:
		using links = std::vector<std::string>;
		using handler = std::function<bool(const links &)>;
	private:
		std::atomic<ULONG> refs {1};
		handler accept;
		bool valid = false;

		static std::string read(IDataObject *data, CLIPFORMAT format, bool unicode)
		{
			FORMATETC fmt {format, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
			STGMEDIUM medium {};
			if(!format || FAILED(data->GetData(&fmt, &medium))) return {};
			struct release { STGMEDIUM &m; ~release() { ReleaseStgMedium(&m); } } cleanup {medium};
			if(medium.tymed != TYMED_HGLOBAL || !medium.hGlobal) return {};
			const auto bytes = GlobalSize(medium.hGlobal);
			if(!bytes || bytes > 1024 * 1024) return {};
			auto *mem = GlobalLock(medium.hGlobal);
			if(!mem) return {};
			struct unlock { HGLOBAL h; ~unlock() { GlobalUnlock(h); } } lock {medium.hGlobal};
			if(!unicode)
			{
				auto p = static_cast<const char *>(mem);
				return std::string(p, std::find(p, p + bytes, '\0'));
			}
			auto p = static_cast<const wchar_t *>(mem);
			auto end = std::find(p, p + bytes / sizeof(wchar_t), L'\0');
			const auto len = static_cast<int>(end - p);
			const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, p, len, nullptr, 0, nullptr, nullptr);
			if(!n) return {};
			std::string text(n, '\0');
			if(!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, p, len, text.data(), n, nullptr, nullptr)) return {};
			return text;
		}

		static links extract(IDataObject *data)
		{
			if(!data) return {};
			struct format { UINT id; bool wide, first_only; };
			static const format formats[] {
				{RegisterClipboardFormatW(L"UniformResourceLocatorW"), true, true},
				{RegisterClipboardFormatW(L"text/x-moz-url"), true, true},
				{CF_UNICODETEXT, true, false},
				{RegisterClipboardFormatW(L"UniformResourceLocator"), false, true},
				{CF_TEXT, false, false}
			};
			for(auto f : formats)
			{
				auto text = read(data, static_cast<CLIPFORMAT>(f.id), f.wide);
				if(text.empty()) continue;
				if(f.first_only) text = text.substr(0, text.find_first_of("\r\n"));
				if(!f.wide && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0))
					continue;
				auto urls = dropped_channels(text);
				if(!urls.empty() || f.first_only) return urls;
			}
			return {};
		}

		static DWORD allowed(DWORD effects)
		{
			return (effects & DROPEFFECT_COPY) ? DROPEFFECT_COPY : effects & DROPEFFECT_LINK;
		}
	public:
		explicit channel_drop(handler fn) : accept(std::move(fn)) {}
		void detach() { accept = {}; valid = false; }
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
		{
			if(!out) return E_POINTER;
			*out = nullptr;
			if(id != __uuidof(IUnknown) && id != __uuidof(IDropTarget)) return E_NOINTERFACE;
			*out = static_cast<IDropTarget *>(this);
			AddRef();
			return S_OK;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const auto remaining = --refs;
			if(!remaining) delete this;
			return remaining;
		}
		HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL, DWORD *effect) override
		{
			if(!effect) return E_POINTER;
			valid = false;
			try { valid = accept && allowed(*effect) && !extract(data).empty(); }
			catch(...) {}
			*effect = valid ? allowed(*effect) : DROPEFFECT_NONE;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD *effect) override
		{
			if(!effect) return E_POINTER;
			*effect = valid ? allowed(*effect) : DROPEFFECT_NONE;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE DragLeave() override { valid = false; return S_OK; }
		HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL, DWORD *effect) override
		{
			if(!effect) return E_POINTER;
			const auto action = valid ? allowed(*effect) : DROPEFFECT_NONE;
			*effect = DROPEFFECT_NONE;
			valid = false;
			if(!action) return S_OK;
			try
			{
				auto urls = extract(data);
				auto callback = accept;
				if(!urls.empty() && callback && callback(urls)) *effect = action;
				return S_OK;
			}
			catch(...) { return E_FAIL; }
		}
	};

	class drop_registration
	{
		HWND window = nullptr;
		channel_drop *target = nullptr;
	public:
		drop_registration() = default;
		drop_registration(const drop_registration &) = delete;
		drop_registration &operator=(const drop_registration &) = delete;
		bool attach(HWND handle, channel_drop::handler callback)
		{
			reset();
			target = new channel_drop(std::move(callback));
			if(FAILED(RegisterDragDrop(handle, target))) { reset(); return false; }
			window = handle;
			return true;
		}
		void reset()
		{
			if(!target) return;
			target->detach();
			if(window) RevokeDragDrop(window);
			target->Release();
			window = nullptr;
			target = nullptr;
		}
		~drop_registration() { reset(); }
	};
}
#endif
