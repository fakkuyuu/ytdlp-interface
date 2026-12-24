#pragma once
#include "../ytdlp-interface/live_drop.hpp"
#include <cassert>

#ifdef _WIN32
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")

namespace live_drop_test
{
	// Emulate a browser transfer without touching the Windows clipboard.
	struct source final : IDataObject
	{
		CLIPFORMAT format = CF_UNICODETEXT;
		std::wstring value;
		std::string ansi;
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **) override { return E_NOINTERFACE; }
		ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
		ULONG STDMETHODCALLTYPE Release() override { return 1; }
		HRESULT STDMETHODCALLTYPE GetData(FORMATETC *request, STGMEDIUM *out) override
		{
			if(request->cfFormat != format || request->tymed != TYMED_HGLOBAL) return DV_E_FORMATETC;
			auto n = ansi.empty() ? (value.size() + 1) * sizeof(wchar_t) : ansi.size() + 1;
			out->tymed = TYMED_HGLOBAL;
			out->hGlobal = GlobalAlloc(GMEM_MOVEABLE, n);
			out->pUnkForRelease = nullptr;
			assert(out->hGlobal);
			auto dest = GlobalLock(out->hGlobal);
			assert(dest);
			if(ansi.empty()) memcpy(dest, value.c_str(), n);
			else memcpy(dest, ansi.c_str(), n);
			GlobalUnlock(out->hGlobal);
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *, FORMATETC *) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE SetData(FORMATETC *, STGMEDIUM *, BOOL) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC **) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **) override { return E_NOTIMPL; }
	};

	inline void run()
	{
		using namespace live_watch;
		assert(SUCCEEDED(OleInitialize(nullptr)));
		HWND window = CreateWindowExW(0, L"STATIC", L"Watch", WS_POPUP, 0, 0, 200, 200, nullptr, nullptr, nullptr, nullptr);
		assert(window);
		source data;
		settings watched;
		int calls = 0;
		auto add = [&](const channel_drop::links &urls) {
			++calls;
			for(auto &url : urls) watched.add(url);
			return true;
		};
		drop_registration registration;
		assert(registration.attach(window, add));
		registration.reset();
		assert(registration.attach(window, add));
		auto *target = new channel_drop(add);
		auto drag = [&](DWORD effect, bool cancel = false) {
			assert(target->DragEnter(&data, 0, {}, &effect) == S_OK);
			assert(target->DragOver(0, {}, &effect) == S_OK);
			if(cancel) target->DragLeave();
			else assert(target->Drop(&data, 0, {}, &effect) == S_OK);
			return effect;
		};
		data.value = L"https://www.youtube.com/@名前/streams?foo=bar";
		assert(drag(DROPEFFECT_COPY, true) == DROPEFFECT_COPY && !calls);
		assert(drag(DROPEFFECT_MOVE) == DROPEFFECT_NONE && !calls);
		assert(drag(DROPEFFECT_COPY) == DROPEFFECT_COPY && calls == 1);
		assert(watched.channels.front().url == normalize("@名前"));
		data.format = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"UniformResourceLocatorW"));
		assert(drag(DROPEFFECT_LINK) == DROPEFFECT_LINK && watched.channels.size() == 1);
		data.format = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"text/x-moz-url"));
		data.value = L"https://www.youtube.com/@user\n@not_a_second_channel";
		assert(drag(DROPEFFECT_COPY) == DROPEFFECT_COPY && watched.channels.size() == 2);
		data.format = CF_TEXT;
		data.ansi = "https://www.youtube.com/@another";
		assert(drag(DROPEFFECT_COPY) == DROPEFFECT_COPY && watched.channels.size() == 3);
		data.ansi = "https://www.youtube.com/watch?v=0123456789_";
		assert(drag(DROPEFFECT_COPY) == DROPEFFECT_NONE && calls == 4);
		target->detach();
		data.ansi = "@closed";
		assert(drag(DROPEFFECT_COPY) == DROPEFFECT_NONE && calls == 4);
		target->Release();
		registration.reset();
		DestroyWindow(window);
		OleUninitialize();
	}
}
#endif

inline void test_live_drop()
{
	using namespace live_watch;
	auto urls = dropped_channels("https://www.youtube.com/@名前/streams?from=drag\r\n"
		"@名前\nhttps://youtube.com/channel/UC01234567890123456789_-/videos\n"
		"https://example.org/@notyoutube\n");
	assert(urls.size() == 2 && urls.front() == normalize("@名前") && urls.back() == normalize("UC01234567890123456789_-"));
	assert(dropped_channels("https://www.youtube.com/watch?v=12345678901\nfile:///media\nhttps://youtu.be/12345678901").empty());
	assert(dropped_channels("https://www.youtube.com.evil.invalid/@bad").empty());
	assert(dropped_channels("https://www.youtube.com/@" + std::string(2048, 'a')).empty());
#ifdef _WIN32
	live_drop_test::run();
#endif
}
