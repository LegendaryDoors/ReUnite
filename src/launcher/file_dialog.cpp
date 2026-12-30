// ReUnite, GPL-3.0. See file_dialog.h.
#include "launcher/file_dialog.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#endif

#include <string>

namespace reunite::launcher
{
    namespace
    {
#if defined(_WIN32)
        struct Filter
        {
            const wchar_t *name;
            const wchar_t *pattern;
        };

        // folder: pick a folder instead of a file (the filters are then unused).
        std::filesystem::path show(void *owner, const wchar_t *title, const Filter *filters, unsigned count, bool folder)
        {
            std::filesystem::path chosen;
            // The dialog wants a single-threaded apartment; when the thread already has COM (SDL may have set it up), use
            // it as it is.
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            IFileOpenDialog *dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
            {
                if (!folder && count > 0u)
                {
                    COMDLG_FILTERSPEC types[4] = {};
                    count = count > 4u ? 4u : count;
                    for (unsigned i = 0; i < count; ++i)
                        types[i] = {filters[i].name, filters[i].pattern};
                    dialog->SetFileTypes(count, types);
                    dialog->SetFileTypeIndex(1u);
                }
                dialog->SetTitle(title);
                FILEOPENDIALOGOPTIONS options = 0;
                if (SUCCEEDED(dialog->GetOptions(&options)))
                    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                       (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
                if (SUCCEEDED(dialog->Show(static_cast<HWND>(owner))))
                {
                    IShellItem *item = nullptr;
                    if (SUCCEEDED(dialog->GetResult(&item)))
                    {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path)
                        {
                            chosen = std::filesystem::path(path);
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                dialog->Release();
            }
            if (SUCCEEDED(com))
                CoUninitialize();
            return chosen;
        }
#endif
    }

    std::filesystem::path chooseDiscImage(void *owner, std::string_view game)
    {
#if defined(_WIN32)
        const Filter filters[] = {{L"Disc images (*.iso)", L"*.iso"}, {L"All files (*.*)", L"*.*"}};
        const std::string title = "Your " + std::string(game) + " disc image";
        std::wstring wide(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, title.data(), static_cast<int>(title.size()), nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, title.data(), static_cast<int>(title.size()), wide.data(), static_cast<int>(wide.size()));
        return show(owner, wide.c_str(), filters, 2u, false);
#else
        (void)owner;
        (void)game;
        return {};
#endif
    }

    std::filesystem::path chooseTexturePackZip(void *owner)
    {
#if defined(_WIN32)
        const Filter filters[] = {{L"HD texture packs (*.zip)", L"*.zip"}, {L"All files (*.*)", L"*.*"}};
        return show(owner, L"Your HD texture pack's .zip file", filters, 2u, false);
#else
        (void)owner;
        return {};
#endif
    }

    std::filesystem::path chooseTexturePackFolder(void *owner)
    {
#if defined(_WIN32)
        return show(owner, L"Your HD texture pack's folder", nullptr, 0u, true);
#else
        (void)owner;
        return {};
#endif
    }
}
