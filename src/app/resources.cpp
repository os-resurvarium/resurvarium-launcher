#include "resources.h"

#include <windows.h>

#include "../core.h"
#include "resource.h"

namespace resources {

namespace {

struct Page {
    const wchar_t* path;
    int id;
    const wchar_t* type;
};

// the page's scripts are ES modules: WebView2 runs a module only with a JavaScript content type
constexpr const wchar_t* JAVASCRIPT = L"text/javascript; charset=utf-8";

const Page PAGES[] = {
    {L"index.html", IDR_INDEX_HTML, L"text/html; charset=utf-8"},
    {L"app.css", IDR_APP_CSS, L"text/css; charset=utf-8"},
    {L"logo.png", IDR_LOGO_PNG, L"image/png"},
    {L"main.js", IDR_MAIN_JS, JAVASCRIPT},
    {L"page/account.js", IDR_PAGE_ACCOUNT_JS, JAVASCRIPT},
    {L"page/bridge.js", IDR_PAGE_BRIDGE_JS, JAVASCRIPT},
    {L"page/dialog.js", IDR_PAGE_DIALOG_JS, JAVASCRIPT},
    {L"page/dock.js", IDR_PAGE_DOCK_JS, JAVASCRIPT},
    {L"page/dom.js", IDR_PAGE_DOM_JS, JAVASCRIPT},
    {L"page/format.js", IDR_PAGE_FORMAT_JS, JAVASCRIPT},
    {L"page/header.js", IDR_PAGE_HEADER_JS, JAVASCRIPT},
    {L"page/i18n.js", IDR_PAGE_I18N_JS, JAVASCRIPT},
    {L"page/notices.js", IDR_PAGE_NOTICES_JS, JAVASCRIPT},
    {L"page/phases.js", IDR_PAGE_PHASES_JS, JAVASCRIPT},
    {L"page/player_card.js", IDR_PAGE_PLAYER_CARD_JS, JAVASCRIPT},
    {L"page/server_view.js", IDR_PAGE_SERVER_VIEW_JS, JAVASCRIPT},
    {L"page/settings.js", IDR_PAGE_SETTINGS_JS, JAVASCRIPT},
    {L"page/store.js", IDR_PAGE_STORE_JS, JAVASCRIPT},
    {L"page/tabs.js", IDR_PAGE_TABS_JS, JAVASCRIPT},
    {L"soldier/body.js", IDR_SOLDIER_BODY_JS, JAVASCRIPT},
    {L"soldier/camera.js", IDR_SOLDIER_CAMERA_JS, JAVASCRIPT},
    {L"soldier/config.js", IDR_SOLDIER_CONFIG_JS, JAVASCRIPT},
    {L"soldier/files.js", IDR_SOLDIER_FILES_JS, JAVASCRIPT},
    {L"soldier/formats.js", IDR_SOLDIER_FORMATS_JS, JAVASCRIPT},
    {L"soldier/icons.js", IDR_SOLDIER_ICONS_JS, JAVASCRIPT},
    {L"soldier/matrix.js", IDR_SOLDIER_MATRIX_JS, JAVASCRIPT},
    {L"soldier/renderer.js", IDR_SOLDIER_RENDERER_JS, JAVASCRIPT},
    {L"soldier/skeleton.js", IDR_SOLDIER_SKELETON_JS, JAVASCRIPT},
    {L"soldier/soldier.js", IDR_SOLDIER_SOLDIER_JS, JAVASCRIPT},
    {L"soldier/surfaces.js", IDR_SOLDIER_SURFACES_JS, JAVASCRIPT},
    {L"soldier/weapon.js", IDR_SOLDIER_WEAPON_JS, JAVASCRIPT},
    {L"soldier/workshop.js", IDR_SOLDIER_WORKSHOP_JS, JAVASCRIPT},
    {L"texts/en.js", IDR_TEXTS_EN_JS, JAVASCRIPT},
    {L"texts/ru.js", IDR_TEXTS_RU_JS, JAVASCRIPT},
    {L"texts/uk.js", IDR_TEXTS_UK_JS, JAVASCRIPT},
    {L"fonts/Play-400-latin.woff2", IDR_FONT_PLAY_400_LATIN, L"font/woff2"},
    {L"fonts/Play-400-cyrillic.woff2", IDR_FONT_PLAY_400_CYRILLIC, L"font/woff2"},
    {L"fonts/Play-700-latin.woff2", IDR_FONT_PLAY_700_LATIN, L"font/woff2"},
    {L"fonts/Play-700-cyrillic.woff2", IDR_FONT_PLAY_700_CYRILLIC, L"font/woff2"},
    {L"fonts/RussoOne-400-latin.woff2", IDR_FONT_RUSSO_LATIN, L"font/woff2"},
    {L"fonts/RussoOne-400-cyrillic.woff2", IDR_FONT_RUSSO_CYRILLIC, L"font/woff2"},
};

std::string_view resource(int id) {
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC found = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));  // RT_RCDATA
    HGLOBAL loaded = found ? LoadResource(module, found) : nullptr;
    if (!loaded) {
        return {};
    }
    return {static_cast<const char*>(LockResource(loaded)), SizeofResource(module, found)};
}

}  // namespace

bool page(const std::wstring& path, std::string_view& bytes, const wchar_t*& content_type) {
    for (const Page& entry : PAGES) {
        if (path == entry.path) {
            bytes = resource(entry.id);
            content_type = entry.type;
            return !bytes.empty();
        }
    }
    return false;
}

const std::string& proxy() {
    static const std::string bytes(resource(IDR_PROXY_DLL));
    return bytes;
}

const std::string& proxy_sha256() {
    static const std::string sha256 = proxy().empty() ? std::string() : core::sha256_hex(proxy());
    return sha256;
}

}  // namespace resources
