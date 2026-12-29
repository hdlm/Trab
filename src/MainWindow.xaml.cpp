#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <commctrl.h>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <shellapi.h>
#include <shobjidl_core.h>
#include <string_view>
#include <unordered_set>
#include <microsoft.ui.xaml.window.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Globalization.NumberFormatting.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Pickers.h>
#include <winrt/Windows.Storage.Streams.h>
#include <stdexcept>
#include <system_error>
#include <utility>

#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "User32.lib")

using namespace winrt;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Media::Imaging;

namespace
{
    constexpr wchar_t ProfileDirectoryName[] = L"profiles";
    constexpr UINT TrayIconMessage = WM_APP + 1;
    constexpr UINT_PTR WindowSubclassIdentifier = 1;
    constexpr UINT TrayIconIdentifier = 1;
    constexpr UINT TrayMenuRestoreCommand = 1;
    constexpr UINT TrayMenuLaunchCommandBase = 100;
    constexpr UINT TrayMenuExitCommand = 2;
    constexpr wchar_t ExclusionFileName[] = L"exclude_processes.txt";
    constexpr wchar_t SettingsFileName[] = L"trab_settings.txt";
    constexpr wchar_t AppIconRelativePath[] = L"Assets\\trab.ico";

    struct CaseInsensitiveHash
    {
        using is_transparent = void;

        size_t operator()(std::wstring_view value) const noexcept
        {
            size_t hash{};
            for (auto character : value)
            {
                hash = hash * 31 + static_cast<size_t>(std::towlower(character));
            }
            return hash;
        }
    };

    struct CaseInsensitiveEqual
    {
        using is_transparent = void;

        bool operator()(std::wstring_view left, std::wstring_view right) const noexcept
        {
            return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(), [](wchar_t leftCharacter, wchar_t rightCharacter)
            {
                return std::towlower(leftCharacter) == std::towlower(rightCharacter);
            });
        }
    };

    using ExcludedProcessNames = std::unordered_set<std::wstring, CaseInsensitiveHash, CaseInsensitiveEqual>;

    std::filesystem::path GetApplicationDirectory()
    {
        std::vector<wchar_t> executablePathBuffer(32768);
        auto pathLength = GetModuleFileNameW(nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
        if (pathLength == 0 || pathLength >= executablePathBuffer.size())
        {
            throw std::system_error(GetLastError(), std::system_category(), "Could not determine the application directory");
        }

        return std::filesystem::path(std::wstring(executablePathBuffer.data(), pathLength)).parent_path();
    }

    std::filesystem::path GetExclusionFilePath()
    {
        return GetApplicationDirectory() / ExclusionFileName;
    }

    std::filesystem::path GetSettingsFilePath()
    {
        return GetApplicationDirectory() / SettingsFileName;
    }

    std::filesystem::path GetAppIconFilePath()
    {
        return GetApplicationDirectory() / AppIconRelativePath;
    }

    std::string_view TrimAsciiWhitespace(std::string_view value) noexcept
    {
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
        {
            value.remove_prefix(1);
        }
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
        {
            value.remove_suffix(1);
        }
        return value;
    }

    bool TryParseInt32(std::string_view text, int32_t& result) noexcept
    {
        if (text.empty())
        {
            return false;
        }
        auto const [parseEnd, error] = std::from_chars(text.data(), text.data() + text.size(), result);
        return error == std::errc{} && parseEnd == text.data() + text.size();
    }

    std::optional<Windows::Graphics::RectInt32> LoadWindowBoundsFromFile(std::filesystem::path const& path)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            return std::nullopt;
        }

        Windows::Graphics::RectInt32 bounds{};
        bool hasWidth = false;
        bool hasHeight = false;
        bool hasX = false;
        bool hasY = false;

        std::string line;
        bool firstLine = true;
        while (std::getline(input, line))
        {
            if (firstLine && line.starts_with("\xEF\xBB\xBF"))
            {
                line.erase(0, 3);
            }
            firstLine = false;

            auto trimmed = TrimAsciiWhitespace(line);
            if (trimmed.empty() || trimmed.starts_with('#'))
            {
                continue;
            }

            auto separator = trimmed.find('=');
            if (separator == std::string_view::npos)
            {
                continue;
            }

            auto key = TrimAsciiWhitespace(trimmed.substr(0, separator));
            auto value = TrimAsciiWhitespace(trimmed.substr(separator + 1));
            int32_t parsedValue{};
            if (!TryParseInt32(value, parsedValue))
            {
                continue;
            }

            if (key == "width")
            {
                bounds.Width = parsedValue;
                hasWidth = true;
            }
            else if (key == "height")
            {
                bounds.Height = parsedValue;
                hasHeight = true;
            }
            else if (key == "x")
            {
                bounds.X = parsedValue;
                hasX = true;
            }
            else if (key == "y")
            {
                bounds.Y = parsedValue;
                hasY = true;
            }
        }

        if (input.bad() || !hasWidth || !hasHeight || !hasX || !hasY || bounds.Width <= 0 || bounds.Height <= 0)
        {
            return std::nullopt;
        }

        return bounds;
    }

    void SaveWindowBoundsToFile(std::filesystem::path const& path, Windows::Graphics::RectInt32 const& bounds)
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            throw std::runtime_error("Could not open trab_settings.txt for writing");
        }

        output << "width=" << bounds.Width << "\r\n"
            << "height=" << bounds.Height << "\r\n"
            << "x=" << bounds.X << "\r\n"
            << "y=" << bounds.Y << "\r\n";

        if (!output)
        {
            throw std::runtime_error("Could not write trab_settings.txt");
        }
    }

    Windows::Graphics::RectInt32 EnsureVisibleWindowBounds(Windows::Graphics::RectInt32 bounds)
    {
        auto right = static_cast<int64_t>(bounds.X) + bounds.Width;
        auto bottom = static_cast<int64_t>(bounds.Y) + bounds.Height;
        RECT targetRect{
            bounds.X,
            bounds.Y,
            static_cast<LONG>(std::clamp<int64_t>(right, (std::numeric_limits<LONG>::min)(), (std::numeric_limits<LONG>::max)())),
            static_cast<LONG>(std::clamp<int64_t>(bottom, (std::numeric_limits<LONG>::min)(), (std::numeric_limits<LONG>::max)()))
        };

        HMONITOR monitor = MonitorFromRect(&targetRect, MONITOR_DEFAULTTONEAREST);
        if (!monitor)
        {
            return bounds;
        }

        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (!GetMonitorInfoW(monitor, &monitorInfo))
        {
            return bounds;
        }

        auto const& workArea = monitorInfo.rcWork;
        auto const workWidth = workArea.right - workArea.left;
        auto const workHeight = workArea.bottom - workArea.top;
        if (workWidth <= 0 || workHeight <= 0)
        {
            return bounds;
        }

        RECT intersection{};
        constexpr LONG MinimumVisibleExtent = 32;
        bool hasVisibleIntersection = IntersectRect(&intersection, &targetRect, &workArea) != FALSE &&
            (intersection.right - intersection.left) >= MinimumVisibleExtent &&
            (intersection.bottom - intersection.top) >= MinimumVisibleExtent;
        if (hasVisibleIntersection)
        {
            return bounds;
        }

        bounds.Width = (std::min)(bounds.Width, static_cast<int32_t>(workWidth));
        bounds.Height = (std::min)(bounds.Height, static_cast<int32_t>(workHeight));
        bounds.X = std::clamp(bounds.X, static_cast<int32_t>(workArea.left), static_cast<int32_t>(workArea.right - bounds.Width));
        bounds.Y = std::clamp(bounds.Y, static_cast<int32_t>(workArea.top), static_cast<int32_t>(workArea.bottom - bounds.Height));
        return bounds;
    }

    std::optional<Windows::Graphics::RectInt32> TryGetWindowRectBounds(HWND window)
    {
        if (!window)
        {
            return std::nullopt;
        }

        RECT rect{};
        if (!GetWindowRect(window, &rect))
        {
            return std::nullopt;
        }

        auto width = static_cast<int32_t>(rect.right - rect.left);
        auto height = static_cast<int32_t>(rect.bottom - rect.top);
        if (width <= 0 || height <= 0)
        {
            return std::nullopt;
        }

        return Windows::Graphics::RectInt32{
            static_cast<int32_t>(rect.left),
            static_cast<int32_t>(rect.top),
            width,
            height
        };
    }

    std::optional<Windows::Graphics::RectInt32> TryGetNormalWindowBounds(HWND window)
    {
        if (!window)
        {
            return std::nullopt;
        }

        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowPlacement(window, &placement))
        {
            return std::nullopt;
        }

        auto rect = placement.rcNormalPosition;
        auto width = static_cast<int32_t>(rect.right - rect.left);
        auto height = static_cast<int32_t>(rect.bottom - rect.top);
        if (width <= 0 || height <= 0)
        {
            return std::nullopt;
        }

        if (HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST))
        {
            MONITORINFO monitorInfo{};
            monitorInfo.cbSize = sizeof(monitorInfo);
            if (GetMonitorInfoW(monitor, &monitorInfo))
            {
                rect.left += monitorInfo.rcWork.left - monitorInfo.rcMonitor.left;
                rect.top += monitorInfo.rcWork.top - monitorInfo.rcMonitor.top;
            }
        }

        return Windows::Graphics::RectInt32{
            static_cast<int32_t>(rect.left),
            static_cast<int32_t>(rect.top),
            width,
            height
        };
    }

    ExcludedProcessNames ReadExcludedProcessNames(std::filesystem::path const& path)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error("Could not open exclude_processes.txt for reading");
        }

        ExcludedProcessNames excludedNames;
        std::string line;
        bool firstLine = true;
        while (std::getline(input, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (firstLine && line.starts_with("\xEF\xBB\xBF"))
            {
                line.erase(0, 3);
            }
            firstLine = false;
            if (line.empty())
            {
                continue;
            }
            if (line.size() > static_cast<size_t>((std::numeric_limits<int>::max)()))
            {
                throw std::runtime_error("An exclusion process name is too long");
            }

            auto const lineLength = static_cast<int>(line.size());
            auto wideLength = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(), lineLength, nullptr, 0);
            if (wideLength == 0)
            {
                throw std::system_error(GetLastError(), std::system_category(), "exclude_processes.txt contains invalid UTF-8");
            }
            std::wstring processName(static_cast<size_t>(wideLength), L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(), lineLength, processName.data(), wideLength) != wideLength)
            {
                throw std::system_error(GetLastError(), std::system_category(), "Could not read a process name from exclude_processes.txt");
            }

            auto first = std::find_if_not(processName.begin(), processName.end(), [](wchar_t character)
            {
                return std::iswspace(character) != 0;
            });
            auto last = std::find_if_not(processName.rbegin(), processName.rend(), [](wchar_t character)
            {
                return std::iswspace(character) != 0;
            }).base();
            if (first < last)
            {
                excludedNames.emplace(first, last);
            }
        }
        if (input.bad())
        {
            throw std::runtime_error("Could not read exclude_processes.txt");
        }
        return excludedNames;
    }

    struct CloseWindowsContext
    {
        ExcludedProcessNames const& excludedNames;
        DWORD currentProcessId;
        size_t requestsSent{};
        size_t requestsFailed{};
    };

    BOOL CALLBACK CloseEligibleWindow(HWND window, LPARAM parameter)
    {
        auto& context = *reinterpret_cast<CloseWindowsContext*>(parameter);
        if (!IsWindowVisible(window))
        {
            return TRUE;
        }

        wchar_t title[2]{};
        if (GetWindowTextW(window, title, static_cast<int>(std::size(title))) == 0)
        {
            return TRUE;
        }

        DWORD processId{};
        if (GetWindowThreadProcessId(window, &processId) == 0 || processId == context.currentProcessId)
        {
            return TRUE;
        }

        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
        if (!process)
        {
            return TRUE;
        }

        wchar_t executablePath[32768]{};
        DWORD executablePathLength = static_cast<DWORD>(std::size(executablePath));
        auto processNameAvailable = QueryFullProcessImageNameW(process, 0, executablePath, &executablePathLength) != FALSE;
        CloseHandle(process);
        if (!processNameAvailable || executablePathLength == 0)
        {
            return TRUE;
        }

        std::wstring_view processName(executablePath, executablePathLength);
        auto fileNameStart = processName.find_last_of(L"\\/");
        if (fileNameStart != std::wstring_view::npos)
        {
            processName.remove_prefix(fileNameStart + 1);
        }
        auto extensionStart = processName.find_last_of(L'.');
        if (extensionStart != std::wstring_view::npos && CaseInsensitiveEqual{}(processName.substr(extensionStart), L".exe"))
        {
            processName = processName.substr(0, extensionStart);
        }
        if (context.excludedNames.find(processName) != context.excludedNames.end())
        {
            return TRUE;
        }

        if (PostMessageW(window, WM_CLOSE, 0, 0))
        {
            ++context.requestsSent;
        }
        else
        {
            ++context.requestsFailed;
        }
        return TRUE;
    }

    struct CloseWindowsResult
    {
        size_t requestsSent{};
        size_t requestsFailed{};
    };

    CloseWindowsResult CloseAllEligibleWindows()
    {
        auto excludedNames = ReadExcludedProcessNames(GetExclusionFilePath());
        CloseWindowsContext context{ excludedNames, GetCurrentProcessId() };
        SetLastError(ERROR_SUCCESS);
        if (!EnumWindows(CloseEligibleWindow, reinterpret_cast<LPARAM>(&context)))
        {
            auto error = GetLastError();
            if (error != ERROR_SUCCESS)
            {
                throw std::system_error(error, std::system_category(), "Could not enumerate top-level windows");
            }
            throw std::runtime_error("Could not enumerate top-level windows");
        }
        return { context.requestsSent, context.requestsFailed };
    }

    std::wstring QuotePowerShellString(std::wstring const& value)
    {
        std::wstring quoted = L"'";
        for (auto character : value)
        {
            quoted.push_back(character);
            if (character == L'\'')
            {
                quoted.push_back(L'\'');
            }
        }
        quoted.push_back(L'\'');
        return quoted;
    }

    bool IsExecutableFile(std::filesystem::path const& path) noexcept
    {
        auto attributes = GetFileAttributesW(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    std::optional<std::filesystem::path> TryGetEnvironmentPath(wchar_t const* variableName)
    {
        std::vector<wchar_t> basePath(32768);
        auto pathLength = GetEnvironmentVariableW(variableName, basePath.data(), static_cast<DWORD>(basePath.size()));
        if (pathLength == 0 || pathLength >= basePath.size())
        {
            return std::nullopt;
        }
        return std::filesystem::path(std::wstring(basePath.data(), pathLength));
    }

    std::optional<std::filesystem::path> FindExecutableOnPath(wchar_t const* fileName)
    {
        std::vector<wchar_t> resolvedPath(32768);
        auto resolvedLength = SearchPathW(nullptr, fileName, nullptr, static_cast<DWORD>(resolvedPath.size()), resolvedPath.data(), nullptr);
        if (resolvedLength > 0 && resolvedLength < resolvedPath.size())
        {
            std::filesystem::path candidate(std::wstring(resolvedPath.data(), resolvedLength));
            if (IsExecutableFile(candidate))
            {
                return candidate;
            }
        }
        return std::nullopt;
    }

    std::wstring TrimWideWhitespace(std::wstring_view value)
    {
        while (!value.empty() && std::iswspace(value.front()) != 0)
        {
            value.remove_prefix(1);
        }
        while (!value.empty() && std::iswspace(value.back()) != 0)
        {
            value.remove_suffix(1);
        }
        return std::wstring(value);
    }

    std::wstring ResolveExecutableValue(std::wstring const& command)
    {
        auto trimmed = TrimWideWhitespace(command);
        if (trimmed.empty())
        {
            return trimmed;
        }

        auto fileName = std::filesystem::path(trimmed).filename().wstring();
        auto hasExistingFile = IsExecutableFile(trimmed);

        if (CaseInsensitiveEqual{}(trimmed, L"firefox") ||
            CaseInsensitiveEqual{}(trimmed, L"firefox.exe") ||
            (!hasExistingFile && CaseInsensitiveEqual{}(fileName, L"firefox.exe")))
        {
            std::vector<std::filesystem::path> candidates{
                L"C:\\Program Files\\Mozilla Firefox\\firefox.exe",
                L"C:\\Program Files (x86)\\Mozilla Firefox\\firefox.exe"
            };
            if (auto localAppData = TryGetEnvironmentPath(L"LOCALAPPDATA"))
            {
                candidates.push_back(*localAppData / L"Mozilla Firefox" / L"firefox.exe");
                candidates.push_back(*localAppData / L"Microsoft" / L"WindowsApps" / L"firefox.exe");
            }
            for (auto const& candidate : candidates)
            {
                if (IsExecutableFile(candidate))
                {
                    return candidate.wstring();
                }
            }
            if (auto pathMatch = FindExecutableOnPath(L"firefox.exe"))
            {
                return pathMatch->wstring();
            }
            return trimmed;
        }
        if (CaseInsensitiveEqual{}(trimmed, L"gnucash") ||
            CaseInsensitiveEqual{}(trimmed, L"gnucash.exe") ||
            (!hasExistingFile && CaseInsensitiveEqual{}(fileName, L"gnucash.exe")))
        {
            std::vector<std::filesystem::path> candidates{
                L"C:\\Program Files (x86)\\gnucash\\bin\\gnucash.exe",
                L"C:\\Program Files\\gnucash\\bin\\gnucash.exe"
            };
            for (auto const& candidate : candidates)
            {
                if (IsExecutableFile(candidate))
                {
                    return candidate.wstring();
                }
            }
            if (auto pathMatch = FindExecutableOnPath(L"gnucash.exe"))
            {
                return pathMatch->wstring();
            }
            return trimmed;
        }
        if (CaseInsensitiveEqual{}(trimmed, L"bash") ||
            CaseInsensitiveEqual{}(trimmed, L"git-bash.exe") ||
            (!hasExistingFile && CaseInsensitiveEqual{}(fileName, L"git-bash.exe")))
        {
            std::vector<std::filesystem::path> candidates{
                L"C:\\Program Files\\Git\\git-bash.exe",
                L"C:\\Program Files (x86)\\Git\\git-bash.exe"
            };
            for (auto const& candidate : candidates)
            {
                if (IsExecutableFile(candidate))
                {
                    return candidate.wstring();
                }
            }
            if (auto pathMatch = FindExecutableOnPath(L"git-bash.exe"))
            {
                return pathMatch->wstring();
            }
            return trimmed;
        }
        return trimmed;
    }

    std::pair<std::wstring, std::wstring> ResolveCommandAndArguments(std::wstring const& rawCommand, std::wstring const& rawArguments)
    {
        auto command = TrimWideWhitespace(rawCommand);
        auto arguments = TrimWideWhitespace(rawArguments);
        auto resolved = ResolveExecutableValue(command);
        if (IsExecutableFile(resolved))
        {
            return { std::move(resolved), std::move(arguments) };
        }

        std::wstring firstToken;
        std::wstring inlineArguments;
        if (!command.empty() && command.front() == L'"')
        {
            auto closingQuote = command.find(L'"', 1);
            if (closingQuote != std::wstring::npos)
            {
                firstToken = command.substr(1, closingQuote - 1);
                inlineArguments = TrimWideWhitespace(std::wstring_view(command).substr(closingQuote + 1));
            }
        }
        else
        {
            auto separator = std::find_if(command.begin(), command.end(), [](wchar_t character)
            {
                return std::iswspace(character) != 0;
            });
            if (separator != command.end())
            {
                firstToken.assign(command.begin(), separator);
                inlineArguments = TrimWideWhitespace(std::wstring_view(command).substr(static_cast<size_t>(separator - command.begin())));
            }
        }

        if (!firstToken.empty())
        {
            auto resolvedToken = ResolveExecutableValue(firstToken);
            if (IsExecutableFile(resolvedToken) || FindExecutableOnPath(resolvedToken.c_str()))
            {
                if (!inlineArguments.empty())
                {
                    arguments = arguments.empty() ? std::move(inlineArguments) : inlineArguments + L" " + arguments;
                }
                return { std::move(resolvedToken), std::move(arguments) };
            }
        }

        return { std::move(resolved), std::move(arguments) };
    }

    bool IsPersistentTerminalCommand(std::wstring const& command)
    {
        auto [resolvedExecutable, unusedArguments] = ResolveCommandAndArguments(command, L"");
        auto executableName = std::filesystem::path(resolvedExecutable).filename().wstring();
        if (executableName.size() >= 4 && CaseInsensitiveEqual{}(std::wstring_view(executableName).substr(executableName.size() - 4), L".exe"))
        {
            executableName.resize(executableName.size() - 4);
        }
        return CaseInsensitiveEqual{}(executableName, L"debian") ||
            CaseInsensitiveEqual{}(executableName, L"pwsh") ||
            CaseInsensitiveEqual{}(executableName, L"cmd");
    }

    struct CommandIconOption
    {
        Symbol symbol;
        wchar_t const* name;
    };

    constexpr CommandIconOption CommandIconOptions[] =
    {
        { Symbol::Play, L"Play" },
        { Symbol::Accept, L"Accept" },
        { Symbol::Add, L"Add" },
        { Symbol::AllApps, L"All apps" },
        { Symbol::Attach, L"Attach" },
        { Symbol::Audio, L"Audio" },
        { Symbol::Back, L"Back" },
        { Symbol::Calendar, L"Calendar" },
        { Symbol::Camera, L"Camera" },
        { Symbol::Cancel, L"Cancel" },
        { Symbol::Comment, L"Comment" },
        { Symbol::Accept, L"Accept" },
        { Symbol::World, L"World" },
        { Symbol::Contact, L"Contact" },
        { Symbol::Copy, L"Copy" },
        { Symbol::Delete, L"Delete" },
        { Symbol::Download, L"Download" },
        { Symbol::Edit, L"Edit" },
        { Symbol::Favorite, L"Favorite" },
        { Symbol::Flag, L"Flag" },
        { Symbol::Folder, L"Folder" },
        { Symbol::Globe, L"Globe" },
        { Symbol::Help, L"Help" },
        { Symbol::Home, L"Home" },
        { Symbol::Link, L"Link" },
        { Symbol::List, L"List" },
        { Symbol::Mail, L"Mail" },
        { Symbol::Map, L"Map" },
        { Symbol::Message, L"Message" },
        { Symbol::Microphone, L"Microphone" },
        { Symbol::More, L"More" },
        { Symbol::MusicInfo, L"Music" },
        { Symbol::NewFolder, L"New folder" },
        { Symbol::OpenFile, L"Open file" },
        { Symbol::People, L"People" },
        { Symbol::Phone, L"Phone" },
        { Symbol::Pictures, L"Pictures" },
        { Symbol::Pin, L"Pin" },
        { Symbol::Preview, L"Preview" },
        { Symbol::Refresh, L"Refresh" },
        { Symbol::Remove, L"Remove" },
        { Symbol::Rename, L"Rename" },
        { Symbol::Save, L"Save" },
        { Symbol::Find, L"Find" },
        { Symbol::Setting, L"Settings" },
        { Symbol::Share, L"Share" },
        { Symbol::Shop, L"Shop" },
        { Symbol::Stop, L"Stop" },
        { Symbol::Sync, L"Sync" },
        { Symbol::Tag, L"Tag" },
        { Symbol::Clock, L"Clock" },
        { Symbol::Upload, L"Upload" },
        { Symbol::Video, L"Video" },
        { Symbol::View, L"View" },
        { Symbol::World, L"World" },
        { Symbol::ZoomIn, L"Zoom in" },
        { Symbol::ZoomOut, L"Zoom out" }
    };

    constexpr size_t CommandIconOptionCount = sizeof(CommandIconOptions) / sizeof(CommandIconOptions[0]);

    constexpr uint32_t FindCommandIconIndex(Symbol symbol)
    {
        for (uint32_t index = 0; index < CommandIconOptionCount; ++index)
        {
            if (CommandIconOptions[index].symbol == symbol)
            {
                return index;
            }
        }
        return 0;
    }

    constexpr uint32_t DefaultCommandIconIndex = FindCommandIconIndex(Symbol::Help);

    struct ProfileCommand
    {
        std::wstring command;
        std::wstring arguments;
        int delayMilliseconds{};
        uint32_t iconIndex{};
        std::wstring imagePath;
    };

    std::string EncodeProfileImagePath(std::wstring const& path)
    {
        auto utf8Path = to_string(hstring{ path });
        std::string encodedPath;
        encodedPath.reserve(utf8Path.size());
        for (auto character : utf8Path)
        {
            if (character == '%' || character == ';')
            {
                encodedPath += character == '%' ? "%25" : "%3B";
            }
            else
            {
                encodedPath.push_back(character);
            }
        }
        return encodedPath;
    }

    std::wstring DecodeProfileImagePath(std::string_view encodedPath)
    {
        std::string decodedPath;
        decodedPath.reserve(encodedPath.size());
        for (size_t index = 0; index < encodedPath.size(); ++index)
        {
            auto character = encodedPath[index];
            if (character != '%')
            {
                decodedPath.push_back(character);
                continue;
            }

            if (index + 2 >= encodedPath.size())
            {
                throw std::runtime_error("Profile image path encoding is invalid");
            }
            auto escape = encodedPath.substr(index, 3);
            if (escape == "%25")
            {
                decodedPath.push_back('%');
            }
            else if (escape == "%3B" || escape == "%3b")
            {
                decodedPath.push_back(';');
            }
            else
            {
                throw std::runtime_error("Profile image path encoding is invalid");
            }
            index += 2;
        }
        return std::wstring(to_hstring(decodedPath));
    }

    struct ProfileIconData
    {
        uint32_t iconIndex{ DefaultCommandIconIndex };
        std::wstring imagePath;
    };

    ProfileIconData ParseProfileIconSelection(std::string_view line)
    {
        constexpr std::string_view ProfilePrefix = "@profile;";
        if (!line.starts_with(ProfilePrefix))
        {
            throw std::runtime_error("Profile icon selection entry is invalid");
        }

        auto selectionText = line.substr(ProfilePrefix.size());
        if (selectionText.starts_with("image:"))
        {
            return { DefaultCommandIconIndex, DecodeProfileImagePath(selectionText.substr(6)) };
        }
        if (selectionText.starts_with("icon:"))
        {
            selectionText.remove_prefix(5);
            uint32_t iconIndex{};
            auto const [parseEnd, error] = std::from_chars(selectionText.data(), selectionText.data() + selectionText.size(), iconIndex);
            if (error != std::errc{} || parseEnd != selectionText.data() + selectionText.size() || iconIndex >= CommandIconOptionCount)
            {
                throw std::runtime_error("Profile icon selection is invalid");
            }
            return { iconIndex, {} };
        }
        throw std::runtime_error("Profile icon selection is invalid");
    }

    ProfileCommand ParseProfileCommand(std::string const& line)
    {
        auto firstSeparator = line.find(';');
        if (firstSeparator == std::string::npos)
        {
            return { std::wstring(to_hstring(line)), L"", 0, DefaultCommandIconIndex };
        }

        auto secondSeparator = line.find(';', firstSeparator + 1);
        if (secondSeparator == std::string::npos)
        {
            throw std::runtime_error("Profile command entries must contain command, arguments, and delay");
        }

        auto thirdSeparator = line.find(';', secondSeparator + 1);
        auto delayEnd = thirdSeparator == std::string::npos ? line.size() : thirdSeparator;
        auto delayText = std::string_view(line).substr(secondSeparator + 1, delayEnd - secondSeparator - 1);
        int delayMilliseconds{};
        auto const [delayParseEnd, delayError] = std::from_chars(delayText.data(), delayText.data() + delayText.size(), delayMilliseconds);
        if (delayError != std::errc{} || delayParseEnd != delayText.data() + delayText.size() || delayMilliseconds < 0)
        {
            throw std::runtime_error("Profile command delay must be a non-negative integer");
        }

        uint32_t iconIndex{ DefaultCommandIconIndex };
        std::wstring imagePath;
        if (thirdSeparator != std::string::npos)
        {
            auto selectionText = std::string_view(line).substr(thirdSeparator + 1);
            if (selectionText.starts_with("image:"))
            {
                imagePath = DecodeProfileImagePath(selectionText.substr(6));
            }
            else
            {
                auto const [iconParseEnd, iconError] = std::from_chars(selectionText.data(), selectionText.data() + selectionText.size(), iconIndex);
                if (iconError != std::errc{} || iconParseEnd != selectionText.data() + selectionText.size() || iconIndex >= CommandIconOptionCount)
                {
                    throw std::runtime_error("Profile command icon selection is invalid");
                }
            }
        }

        return {
            std::wstring(to_hstring(line.substr(0, firstSeparator))),
            std::wstring(to_hstring(line.substr(firstSeparator + 1, secondSeparator - firstSeparator - 1))),
            delayMilliseconds,
            iconIndex,
            std::move(imagePath)
        };
    }

    std::wstring BuildPowerShellCommand(ProfileCommand const& command)
    {
        if (command.delayMilliseconds < 0)
        {
            throw std::invalid_argument("Command delay must be a non-negative integer");
        }

        auto [executablePath, arguments] = ResolveCommandAndArguments(command.command, command.arguments);
        auto commandText = L"Start-Process -FilePath " + QuotePowerShellString(executablePath);
        if (!arguments.empty())
        {
            commandText += L" -ArgumentList " + QuotePowerShellString(arguments);
        }
        if (command.delayMilliseconds > 0)
        {
            commandText = L"Start-Sleep -Milliseconds " + std::to_wstring(command.delayMilliseconds) + L"; " + commandText;
        }
        return commandText;
    }

    std::string EncodePowerShellCommand(std::wstring const& command)
    {
        std::string utf16Bytes;
        utf16Bytes.reserve(command.size() * sizeof(wchar_t));
        for (auto character : command)
        {
            auto value = static_cast<uint16_t>(character);
            utf16Bytes.push_back(static_cast<char>(value & 0xFF));
            utf16Bytes.push_back(static_cast<char>((value >> 8) & 0xFF));
        }

        constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string encoded;
        encoded.reserve(((utf16Bytes.size() + 2) / 3) * 4);
        for (size_t index = 0; index < utf16Bytes.size(); index += 3)
        {
            auto remaining = utf16Bytes.size() - index;
            auto first = static_cast<uint8_t>(utf16Bytes[index]);
            auto second = remaining > 1 ? static_cast<uint8_t>(utf16Bytes[index + 1]) : 0;
            auto third = remaining > 2 ? static_cast<uint8_t>(utf16Bytes[index + 2]) : 0;
            auto block = (static_cast<uint32_t>(first) << 16) |
                (static_cast<uint32_t>(second) << 8) | static_cast<uint32_t>(third);

            encoded.push_back(alphabet[(block >> 18) & 0x3F]);
            encoded.push_back(alphabet[(block >> 12) & 0x3F]);
            encoded.push_back(remaining > 1 ? alphabet[(block >> 6) & 0x3F] : '=');
            encoded.push_back(remaining > 2 ? alphabet[block & 0x3F] : '=');
        }
        return encoded;
    }

    std::optional<std::filesystem::path> FindPowerShellExecutable()
    {
        std::vector<std::filesystem::path> executableCandidates;
        auto addInstallPath = [&executableCandidates](wchar_t const* variableName, std::initializer_list<wchar_t const*> subPaths)
        {
            auto basePath = TryGetEnvironmentPath(variableName);
            if (!basePath)
            {
                return;
            }

            auto candidate = std::move(*basePath);
            for (auto const* subPath : subPaths)
            {
                candidate /= subPath;
            }
            executableCandidates.push_back(std::move(candidate));
        };

        addInstallPath(L"ProgramW6432", { L"PowerShell", L"7", L"pwsh.exe" });
        addInstallPath(L"ProgramFiles", { L"PowerShell", L"7", L"pwsh.exe" });
        addInstallPath(L"LOCALAPPDATA", { L"Programs", L"PowerShell", L"7", L"pwsh.exe" });
        addInstallPath(L"LOCALAPPDATA", { L"Microsoft", L"WindowsApps", L"pwsh.exe" });

        for (auto const& candidate : executableCandidates)
        {
            if (IsExecutableFile(candidate))
            {
                return candidate;
            }
        }

        return FindExecutableOnPath(L"pwsh.exe");
    }

    void LaunchPowerShellCommand(std::wstring const& command, bool keepConsoleOpen)
    {
        auto executable = FindPowerShellExecutable();
        if (!executable)
        {
            throw std::system_error(ERROR_FILE_NOT_FOUND, std::system_category(), "PowerShell 7 (pwsh.exe) was not found in the standard installation locations or PATH");
        }

        auto executablePath = executable->wstring();
        auto encodedCommand = EncodePowerShellCommand(command);
        std::wstring commandLine = L"\"" + executablePath + L"\" -NoProfile ";
        if (keepConsoleOpen)
        {
            commandLine += L"-NoExit ";
        }
        commandLine += L"-NoLogo -EncodedCommand ";
        commandLine.append(encodedCommand.begin(), encodedCommand.end());

        STARTUPINFOW startupInfo{};
        startupInfo.cb = sizeof(startupInfo);
        PROCESS_INFORMATION processInfo{};
        if (!CreateProcessW(executablePath.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &startupInfo, &processInfo))
        {
            throw std::system_error(GetLastError(), std::system_category(), "Could not launch PowerShell 7");
        }

        CloseHandle(processInfo.hThread);
        CloseHandle(processInfo.hProcess);
    }
}

namespace winrt::Trab::implementation
{
    void MainWindow::ThemeToggle_Toggled(IInspectable const&, RoutedEventArgs const&)
    {
        auto isDarkMode = ThemeToggle().IsOn();
        ThemeModeHeader().Text(isDarkMode ? L"Dark mode" : L"Light mode");
        RootGrid().RequestedTheme(isDarkMode ? ElementTheme::Dark : ElementTheme::Light);
    }

    void MainWindow::InitializeComponent()
    {
        MainWindowT::InitializeComponent();
        RootGrid().RequestedTheme(ElementTheme::Light);

        auto windowNative = this->try_as<::IWindowNative>();
        if (windowNative)
        {
            windowNative->get_WindowHandle(&m_windowHandle);
        }

        auto appWindow = AppWindow();
        appWindow.Title(L"Trab - Have a great workday");
        ApplyWindowIcon(appWindow);
        ApplyInitialWindowBounds(appWindow);

        if (!m_windowHandle || !SetWindowSubclass(m_windowHandle, WindowSubclassProc, WindowSubclassIdentifier, reinterpret_cast<DWORD_PTR>(this)))
        {
            MessageBoxW(m_windowHandle, L"Trab could not enable minimizing to the system tray.", L"Trab", MB_OK | MB_ICONERROR);
        }

        std::vector<wchar_t> executablePathBuffer(32768);
        auto pathLength = GetModuleFileNameW(nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
        if (pathLength == 0 || pathLength >= executablePathBuffer.size())
        {
            ShowMessageAsync(L"Profile loading failed", L"Could not determine the application directory.");
            return;
        }

        auto executablePath = std::filesystem::path(std::wstring(executablePathBuffer.data(), pathLength));
        auto targetDirectory = executablePath.parent_path() / ProfileDirectoryName;
        try
        {
            if (!std::filesystem::exists(targetDirectory))
            {
                RefreshLaunchProfiles();
                return;
            }

            std::vector<std::filesystem::path> profileFiles;
            for (auto const& entry : std::filesystem::directory_iterator(targetDirectory))
            {
                auto extension = entry.path().extension().wstring();
                std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t character)
                {
                    return static_cast<wchar_t>(std::towlower(character));
                });
                if (entry.is_regular_file() && extension == L".txt")
                {
                    profileFiles.push_back(entry.path());
                }
            }
            std::sort(profileFiles.begin(), profileFiles.end());

            for (auto const& profileFile : profileFiles)
            {
                auto fileStem = profileFile.stem().wstring();
                auto profileName = fileStem;
                if (fileStem.starts_with(L"Profile") && fileStem.size() > 7 &&
                    std::all_of(fileStem.begin() + 7, fileStem.end(), [](wchar_t character)
                    {
                        return character >= L'0' && character <= L'9';
                    }))
                {
                    profileName = L"Profile " + fileStem.substr(7);
                }

                ComboBoxItem profileItem;
                profileItem.Content(box_value(hstring{ profileName }));
                ProfileComboBox().Items().Append(profileItem);

                if (profileName.starts_with(L"Profile "))
                {
                    auto numberText = profileName.substr(8);
                    if (!numberText.empty() && std::all_of(numberText.begin(), numberText.end(), [](wchar_t character)
                    {
                        return character >= L'0' && character <= L'9';
                    }))
                    {
                        uint32_t number = 0;
                        bool numberFits = true;
                        for (auto digitCharacter : numberText)
                        {
                            auto digit = static_cast<uint32_t>(digitCharacter - L'0');
                            if (number > ((std::numeric_limits<uint32_t>::max)() - digit) / 10)
                            {
                                numberFits = false;
                                break;
                            }
                            number = number * 10 + digit;
                        }

                        if (numberFits && number < (std::numeric_limits<uint32_t>::max)())
                        {
                            m_nextProfileNumber = (std::max)(m_nextProfileNumber, number + 1);
                        }
                    }
                }
            }
        }
        catch (std::filesystem::filesystem_error const& error)
        {
            ShowMessageAsync(L"Profile loading failed", to_hstring(error.what()));
        }

        RefreshLaunchProfiles();
    }

    void MainWindow::ApplyWindowIcon(Microsoft::UI::Windowing::AppWindow const& appWindow)
    {
        if (!appWindow)
        {
            return;
        }

        try
        {
            auto iconPath = GetAppIconFilePath();
            std::error_code fileError;
            if (std::filesystem::is_regular_file(iconPath, fileError) && !fileError)
            {
                appWindow.SetIcon(hstring{ iconPath.wstring() });
            }
        }
        catch (hresult_error const&)
        {
        }
        catch (std::exception const&)
        {
        }
    }

    void MainWindow::ApplyInitialWindowBounds(Microsoft::UI::Windowing::AppWindow const& appWindow)
    {
        std::optional<Windows::Graphics::RectInt32> savedBounds;
        try
        {
            savedBounds = LoadWindowBoundsFromFile(GetSettingsFilePath());
        }
        catch (std::exception const&)
        {
        }

        if (savedBounds)
        {
            auto visibleBounds = EnsureVisibleWindowBounds(*savedBounds);
            appWindow.MoveAndResize(visibleBounds);
            m_lastWindowBounds = visibleBounds;
            return;
        }

        auto dpi = m_windowHandle ? GetDpiForWindow(m_windowHandle) : 0u;
        auto rasterizationScale = dpi > 0 ? static_cast<double>(dpi) / static_cast<double>(USER_DEFAULT_SCREEN_DPI) : 1.0;
        appWindow.Resize({
            static_cast<int32_t>(std::lround(410.0 * rasterizationScale)),
            static_cast<int32_t>(std::lround(660.0 * rasterizationScale)) });
    }

    void MainWindow::UpdateLastWindowBounds()
    {
        if (!m_windowHandle || !IsWindowVisible(m_windowHandle) || IsIconic(m_windowHandle) || IsZoomed(m_windowHandle))
        {
            return;
        }

        if (auto bounds = TryGetWindowRectBounds(m_windowHandle))
        {
            m_lastWindowBounds = bounds;
        }
    }

    void MainWindow::SaveWindowSettings()
    {
        UpdateLastWindowBounds();
        auto bounds = m_lastWindowBounds;
        if (!bounds)
        {
            bounds = TryGetNormalWindowBounds(m_windowHandle);
        }
        if (!bounds)
        {
            return;
        }

        try
        {
            SaveWindowBoundsToFile(GetSettingsFilePath(), *bounds);
        }
        catch (std::exception const&)
        {
        }
    }

    bool MainWindow::AddTrayIcon()
    {
        if (m_trayIconAdded)
        {
            return true;
        }

        NOTIFYICONDATAW iconData{};
        iconData.cbSize = sizeof(iconData);
        iconData.hWnd = m_windowHandle;
        iconData.uID = TrayIconIdentifier;
        iconData.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        iconData.uCallbackMessage = TrayIconMessage;
        iconData.hIcon = reinterpret_cast<HICON>(GetClassLongPtrW(m_windowHandle, GCLP_HICONSM));
        if (!iconData.hIcon)
        {
            iconData.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        }
        wcscpy_s(iconData.szTip, L"Trab - Have a great workday");

        m_trayIconAdded = Shell_NotifyIconW(NIM_ADD, &iconData) != FALSE;
        return m_trayIconAdded;
    }

    void MainWindow::RemoveTrayIcon()
    {
        if (!m_trayIconAdded)
        {
            return;
        }

        NOTIFYICONDATAW iconData{};
        iconData.cbSize = sizeof(iconData);
        iconData.hWnd = m_windowHandle;
        iconData.uID = TrayIconIdentifier;
        Shell_NotifyIconW(NIM_DELETE, &iconData);
        m_trayIconAdded = false;
    }

    void MainWindow::RestoreFromTray()
    {
        RemoveTrayIcon();
        ShowWindow(m_windowHandle, SW_RESTORE);
        SetForegroundWindow(m_windowHandle);
    }

    void MainWindow::ShowTrayContextMenu()
    {
        HMENU menu = CreatePopupMenu();
        if (!menu)
        {
            MessageBoxW(m_windowHandle, L"Could not open the system tray menu.", L"Trab", MB_OK | MB_ICONERROR);
            return;
        }

        std::vector<Button> launchButtons;
        auto launchItems = LaunchProfilesPanel().Items();
        for (uint32_t itemIndex = 0; itemIndex < launchItems.Size(); ++itemIndex)
        {
            auto button = launchItems.GetAt(itemIndex).try_as<Button>();
            if (button && button.Tag())
            {
                launchButtons.push_back(button);
            }
        }

        bool menuCreated = AppendMenuW(menu, MF_STRING, TrayMenuRestoreCommand, L"Restore") != FALSE;
        if (menuCreated && !launchButtons.empty())
        {
            menuCreated = AppendMenuW(menu, MF_SEPARATOR, 0, nullptr) != FALSE;
            for (size_t index = 0; menuCreated && index < launchButtons.size(); ++index)
            {
                hstring labelText;
                auto cardContent = launchButtons[index].Content().try_as<Grid>();
                if (cardContent)
                {
                    for (auto const& child : cardContent.Children())
                    {
                        auto description = child.try_as<TextBlock>();
                        if (description)
                        {
                            labelText = description.Text();
                            break;
                        }
                    }
                }
                if (labelText.empty())
                {
                    labelText = L"Launch";
                }
                menuCreated = AppendMenuW(menu, MF_STRING, TrayMenuLaunchCommandBase + static_cast<UINT>(index), labelText.c_str()) != FALSE;
            }
        }
        if (menuCreated && !launchButtons.empty())
        {
            menuCreated = AppendMenuW(menu, MF_SEPARATOR, 0, nullptr) != FALSE;
        }
        if (menuCreated)
        {
            menuCreated = AppendMenuW(menu, MF_STRING, TrayMenuExitCommand, L"Exit") != FALSE;
        }
        if (!menuCreated)
        {
            DestroyMenu(menu);
            MessageBoxW(m_windowHandle, L"Could not open the system tray menu.", L"Trab", MB_OK | MB_ICONERROR);
            return;
        }

        POINT cursorPosition{};
        GetCursorPos(&cursorPosition);
        SetForegroundWindow(m_windowHandle);
        auto command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, cursorPosition.x, cursorPosition.y, 0, m_windowHandle, nullptr);
        DestroyMenu(menu);
        PostMessageW(m_windowHandle, WM_NULL, 0, 0);

        if (command == TrayMenuRestoreCommand)
        {
            RestoreFromTray();
        }
        else if (command >= TrayMenuLaunchCommandBase && command - TrayMenuLaunchCommandBase < launchButtons.size())
        {
            LaunchProfile_Click(launchButtons[command - TrayMenuLaunchCommandBase], RoutedEventArgs{});
        }
        else if (command == TrayMenuExitCommand)
        {
            PostMessageW(m_windowHandle, WM_CLOSE, 0, 0);
        }
    }

    LRESULT CALLBACK MainWindow::WindowSubclassProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData)
    {
        auto self = reinterpret_cast<MainWindow*>(referenceData);
        if (message == WM_MOVE || (message == WM_SIZE && wParam == SIZE_RESTORED))
        {
            self->UpdateLastWindowBounds();
        }
        else if (message == WM_SIZE && wParam == SIZE_MINIMIZED)
        {
            if (self->AddTrayIcon())
            {
                ShowWindow(window, SW_HIDE);
            }
            else
            {
                MessageBoxW(window, L"Trab could not add its icon to the system tray. The window will be restored.", L"Trab", MB_OK | MB_ICONERROR);
                ShowWindow(window, SW_RESTORE);
            }
        }
        else if (message == TrayIconMessage)
        {
            if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK)
            {
                self->RestoreFromTray();
                return 0;
            }
            if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU)
            {
                self->ShowTrayContextMenu();
                return 0;
            }
        }
        else if (message == WM_CLOSE || message == WM_NCDESTROY)
        {
            if (message == WM_CLOSE)
            {
                self->SaveWindowSettings();
            }
            self->RemoveTrayIcon();
            if (message == WM_NCDESTROY)
            {
                RemoveWindowSubclass(window, WindowSubclassProc, subclassId);
            }
        }

        return DefSubclassProc(window, message, wParam, lParam);
    }

    void MainWindow::CloseAllWindows_Click(IInspectable const&, RoutedEventArgs const&)
    {
        try
        {
            auto result = CloseAllEligibleWindows();
            auto message = L"Close requests sent to " + std::to_wstring(result.requestsSent) + L" windows.";
            if (result.requestsFailed != 0)
            {
                message += L" " + std::to_wstring(result.requestsFailed) + L" windows could not be contacted.";
            }
            ShowMessageAsync(L"Close all", hstring{ message });
        }
        catch (std::exception const& error)
        {
            ShowMessageAsync(L"Close all failed", to_hstring(error.what()));
        }
    }

    void MainWindow::MainPivot_SelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        if (MainPivot().SelectedIndex() == 0)
        {
            RefreshLaunchProfiles();
        }
    }

    void MainWindow::LaunchProfilesPanel_SizeChanged(IInspectable const&, SizeChangedEventArgs const& args)
    {
        constexpr double CardWidth = 168.0;
        constexpr double CardSpacing = 6.0;

        auto availableWidth = args.NewSize().Width;
        auto columnCount = availableWidth > 0.0
            ? static_cast<int32_t>((availableWidth + CardSpacing) / (CardWidth + CardSpacing))
            : 1;
        columnCount = std::clamp(columnCount, availableWidth > CardWidth ? 3 : 1, 4);

        if (auto itemsPanel = LaunchProfilesPanel().ItemsPanelRoot().try_as<ItemsWrapGrid>())
        {
            itemsPanel.MaximumRowsOrColumns(columnCount);
        }
    }

    void MainWindow::RefreshLaunchProfiles()
    {
        LaunchProfilesPanel().Items().Clear();

        try
        {
            std::vector<wchar_t> executablePathBuffer(32768);
            auto pathLength = GetModuleFileNameW(nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
            if (pathLength == 0 || pathLength >= executablePathBuffer.size())
            {
                throw std::system_error(GetLastError(), std::system_category(), "Could not determine the application directory");
            }

            auto executablePath = std::filesystem::path(std::wstring(executablePathBuffer.data(), pathLength));
            auto targetDirectory = executablePath.parent_path() / ProfileDirectoryName;
            if (!std::filesystem::exists(targetDirectory))
            {
                TextBlock emptyMessage;
                emptyMessage.Text(L"No profiles found.");
                LaunchProfilesPanel().Items().Append(emptyMessage);
                return;
            }

            std::vector<std::filesystem::path> profileFiles;
            for (auto const& entry : std::filesystem::directory_iterator(targetDirectory))
            {
                auto extension = entry.path().extension().wstring();
                std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t character)
                {
                    return static_cast<wchar_t>(std::towlower(character));
                });
                if (entry.is_regular_file() && extension == L".txt")
                {
                    profileFiles.push_back(entry.path());
                }
            }
            std::sort(profileFiles.begin(), profileFiles.end());

            uint32_t profileIndex = 0;
            for (auto const& profileFile : profileFiles)
            {
                std::ifstream input(profileFile);
                if (!input)
                {
                    throw std::runtime_error("Could not open a profile file for reading");
                }

                std::string description;
                std::getline(input, description);
                if (!description.empty() && description.back() == '\r')
                {
                    description.pop_back();
                }
                if (input.bad())
                {
                    throw std::runtime_error("Could not read a profile file");
                }

                uint32_t profileIconIndex = DefaultCommandIconIndex;
                std::wstring profileImagePath;
                bool hasProfileIconSelection = false;
                std::string commandLine;
                while (std::getline(input, commandLine))
                {
                    if (!commandLine.empty() && commandLine.back() == '\r')
                    {
                        commandLine.pop_back();
                    }
                    if (std::all_of(commandLine.begin(), commandLine.end(), [](unsigned char character)
                    {
                        return std::isspace(character) != 0;
                    }))
                    {
                        continue;
                    }
                    if (std::string_view(commandLine).starts_with("@profile;"))
                    {
                        auto profileIcon = ParseProfileIconSelection(commandLine);
                        profileIconIndex = profileIcon.iconIndex;
                        profileImagePath = std::move(profileIcon.imagePath);
                        hasProfileIconSelection = true;
                        continue;
                    }

                    auto profileCommand = ParseProfileCommand(commandLine);
                    if (!hasProfileIconSelection)
                    {
                        profileIconIndex = profileCommand.iconIndex;
                        profileImagePath = std::move(profileCommand.imagePath);
                    }
                    break;
                }
                if (input.bad())
                {
                    throw std::runtime_error("Could not read a profile file");
                }

                auto profileName = profileFile.stem().wstring();
                if (profileName.starts_with(L"Profile") && profileName.size() > 7 &&
                    std::all_of(profileName.begin() + 7, profileName.end(), [](wchar_t character)
                    {
                        return character >= L'0' && character <= L'9';
                    }))
                {
                    profileName = L"Profile " + profileName.substr(7);
                }

                TextBlock profileText;
                profileText.Text(to_hstring(description));
                profileText.FontSize(16);
                profileText.TextWrapping(TextWrapping::Wrap);
                profileText.TextAlignment(TextAlignment::Center);

                Grid cardContent;
                cardContent.ColumnSpacing(6);
                cardContent.RowSpacing(9);
                cardContent.HorizontalAlignment(HorizontalAlignment::Center);
                RowDefinition iconRow;
                iconRow.Height(GridLength{ 1, GridUnitType::Auto });
                cardContent.RowDefinitions().Append(iconRow);
                RowDefinition descriptionRow;
                descriptionRow.Height(GridLength{ 1, GridUnitType::Auto });
                cardContent.RowDefinitions().Append(descriptionRow);
                if (profileImagePath.empty())
                {
                    SymbolIcon profileIcon(CommandIconOptions[profileIconIndex].symbol);
                    profileIcon.Width(24);
                    profileIcon.Height(24);
                    Viewbox profileIconView;
                    profileIconView.Width(72);
                    profileIconView.Height(72);
                    profileIconView.Child(profileIcon);
                    Grid::SetRow(profileIconView, 0);
                    cardContent.Children().Append(profileIconView);
                }
                else
                {
                    Image profileImage;
                    profileImage.Width(72);
                    profileImage.Height(72);
                    profileImage.Stretch(Media::Stretch::Uniform);
                    Grid::SetRow(profileImage, 0);
                    cardContent.Children().Append(profileImage);
                    DisplayCommandImageAsync(profileImage, std::move(profileImagePath));
                }
                Grid::SetRow(profileText, 1);
                cardContent.Children().Append(profileText);

                Button profileButton;
                profileButton.Width(168);
                profileButton.Height(144);
                profileButton.Content(cardContent);
                profileButton.HorizontalAlignment(HorizontalAlignment::Stretch);
                profileButton.HorizontalContentAlignment(HorizontalAlignment::Center);
                profileButton.Name(hstring{ profileName });
                profileButton.Tag(box_value(hstring{ profileFile.wstring() }));
                profileButton.Click({ this, &MainWindow::LaunchProfile_Click });

                LaunchProfilesPanel().Items().Append(profileButton);
                ++profileIndex;
            }

            if (profileFiles.empty())
            {
                TextBlock emptyMessage;
                emptyMessage.Text(L"No profiles found.");
                LaunchProfilesPanel().Items().Append(emptyMessage);
            }

            TextBlock closeAllText;
            closeAllText.Text(L"Close all");
            closeAllText.FontSize(16);
            closeAllText.TextWrapping(TextWrapping::Wrap);
            closeAllText.TextAlignment(TextAlignment::Center);

            SymbolIcon closeAllIcon(Symbol::Cancel);
            closeAllIcon.Width(24);
            closeAllIcon.Height(24);
            Viewbox closeAllIconView;
            closeAllIconView.Width(72);
            closeAllIconView.Height(72);
            closeAllIconView.Child(closeAllIcon);

            Grid closeAllContent;
            closeAllContent.ColumnSpacing(6);
            closeAllContent.RowSpacing(9);
            closeAllContent.HorizontalAlignment(HorizontalAlignment::Center);
            RowDefinition closeAllIconRow;
            closeAllIconRow.Height(GridLength{ 1, GridUnitType::Auto });
            closeAllContent.RowDefinitions().Append(closeAllIconRow);
            RowDefinition closeAllDescriptionRow;
            closeAllDescriptionRow.Height(GridLength{ 1, GridUnitType::Auto });
            closeAllContent.RowDefinitions().Append(closeAllDescriptionRow);
            Grid::SetRow(closeAllIconView, 0);
            closeAllContent.Children().Append(closeAllIconView);
            Grid::SetRow(closeAllText, 1);
            closeAllContent.Children().Append(closeAllText);

            Button closeAllButton;
            closeAllButton.Width(168);
            closeAllButton.Height(144);
            closeAllButton.Content(closeAllContent);
            closeAllButton.HorizontalAlignment(HorizontalAlignment::Stretch);
            closeAllButton.HorizontalContentAlignment(HorizontalAlignment::Center);
            closeAllButton.Name(L"CloseAllWindows");
            closeAllButton.Click({ this, &MainWindow::CloseAllWindows_Click });
            LaunchProfilesPanel().Items().Append(closeAllButton);
        }
        catch (std::exception const& error)
        {
            ShowMessageAsync(L"Profile list refresh failed", to_hstring(error.what()));
        }
    }

    void MainWindow::NewProfileButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto profileName = L"Profile " + std::to_wstring(m_nextProfileNumber++);
        ComboBoxItem profileItem;
        profileItem.Content(box_value(hstring{ profileName }));
        ProfileComboBox().Items().Append(profileItem);
        ProfileComboBox().SelectedItem(profileItem);
    }

    void MainWindow::ProfileComboBox_SelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        CommandInputsPanel().Children().Clear();
        auto selectedItem = ProfileComboBox().SelectedItem();
        auto hasSelection = static_cast<bool>(selectedItem);
        AddCommandButton().Visibility(hasSelection ? Visibility::Visible : Visibility::Collapsed);

        if (!hasSelection)
        {
            return;
        }

        auto profileName = unbox_value<hstring>(selectedItem.as<ComboBoxItem>().Content());
        auto profileKey = std::wstring(profileName);
        auto& description = m_profileDescriptions[profileKey];
        description = TextBox();
        description.PlaceholderText(L"Profile description");
        auto& profileIcon = m_profileIcons[profileKey];
        profileIcon = ProfileIconSelection{};
        profileIcon.iconIndex = DefaultCommandIconIndex;
        profileIcon.button = Button();
        profileIcon.button.Width(40);
        profileIcon.button.Height(32);
        profileIcon.button.Content(SymbolIcon(CommandIconOptions[profileIcon.iconIndex].symbol));
        ToolTipService::SetToolTip(profileIcon.button, box_value(hstring{ L"Choose profile icon or image" }));
        profileIcon.button.Click({ this, &MainWindow::ChooseIcon_Click });
        AddDescriptionInput(description, profileIcon.button);

        auto& commands = m_profileCommands[profileKey];
        commands.clear();

        auto fileName = profileKey;
        fileName.erase(std::remove(fileName.begin(), fileName.end(), L' '), fileName.end());

        try
        {
            std::vector<wchar_t> executablePathBuffer(32768);
            auto pathLength = GetModuleFileNameW(nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
            if (pathLength == 0)
            {
                throw std::system_error(GetLastError(), std::system_category(), "Could not determine the application directory");
            }
            if (pathLength >= executablePathBuffer.size())
            {
                throw std::runtime_error("The application path is too long");
            }

            auto executablePath = std::filesystem::path(std::wstring(executablePathBuffer.data(), pathLength));
            auto targetPath = executablePath.parent_path() / ProfileDirectoryName / (fileName + L".txt");
            if (!std::filesystem::exists(targetPath))
            {
                return;
            }

            std::ifstream input(targetPath);
            if (!input)
            {
                throw std::runtime_error("Could not open the profile file for reading");
            }

            std::string line;
            if (std::getline(input, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                description.Text(to_hstring(line));
            }

            bool hasProfileIconSelection = false;
            while (std::getline(input, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }

                if (std::string_view(line).starts_with("@profile;"))
                {
                    auto profileIconData = ParseProfileIconSelection(line);
                    profileIcon.iconIndex = profileIconData.iconIndex;
                    profileIcon.imagePath = std::move(profileIconData.imagePath);
                    hasProfileIconSelection = true;
                    continue;
                }

                auto profileCommand = ParseProfileCommand(line);
                if (!hasProfileIconSelection && commands.empty())
                {
                    profileIcon.iconIndex = profileCommand.iconIndex;
                    profileIcon.imagePath = profileCommand.imagePath;
                }
                CommandRow command;
                command.command.Text(hstring{ profileCommand.command });
                command.arguments.Text(hstring{ profileCommand.arguments });
                command.delay.Value(profileCommand.delayMilliseconds);
                command.iconIndex = profileCommand.iconIndex;
                command.imagePath = std::move(profileCommand.imagePath);
                commands.push_back(command);
                AddCommandRow(commands.back());
            }

            if (input.bad())
            {
                throw std::runtime_error("Could not read the profile file");
            }

            if (profileIcon.imagePath.empty())
            {
                profileIcon.button.Content(SymbolIcon(CommandIconOptions[profileIcon.iconIndex].symbol));
            }
            else
            {
                Image profileImage;
                profileImage.Width(24);
                profileImage.Height(24);
                profileImage.Stretch(Media::Stretch::Uniform);
                profileIcon.button.Content(profileImage);
                DisplayCommandImageAsync(profileImage, profileIcon.imagePath);
            }
        }
        catch (std::exception const& error)
        {
            ShowMessageAsync(L"Profile loading failed", to_hstring(error.what()));
        }
    }

    void MainWindow::AddCommandButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto selectedItem = ProfileComboBox().SelectedItem();
        if (!selectedItem)
        {
            return;
        }

        CommandRow command;
        command.iconIndex = DefaultCommandIconIndex;

        auto profileName = unbox_value<hstring>(selectedItem.as<ComboBoxItem>().Content());
        auto& commands = m_profileCommands[std::wstring(profileName)];
        commands.push_back(command);
        AddCommandRow(commands.back());
    }

    void MainWindow::AddDescriptionInput(TextBox const& description, Button const& iconButton)
    {
        StackPanel descriptionRow;
        descriptionRow.Orientation(Orientation::Horizontal);
        descriptionRow.Spacing(8);
        descriptionRow.Margin(Thickness{ 0, 0, 0, 8 });
        description.Width(600);
        descriptionRow.Children().Append(description);
        descriptionRow.Children().Append(iconButton);
        CommandInputsPanel().Children().Append(descriptionRow);
    }

    void MainWindow::AddCommandRow(CommandRow& command)
    {
        StackPanel row;
        row.Orientation(Orientation::Horizontal);
        row.Spacing(8);
        row.Margin(Thickness{ 0, 0, 0, 8 });
        row.Tag(command.command);
        row.VerticalAlignment(VerticalAlignment::Center);

        command.command.PlaceholderText(L"Command");
        command.command.Width(260);
        row.Children().Append(command.command);

        command.arguments.PlaceholderText(L"Arguments");
        command.arguments.Width(300);
        row.Children().Append(command.arguments);

        Windows::Globalization::NumberFormatting::DecimalFormatter formatter;
        formatter.FractionDigits(0);
        Windows::Globalization::NumberFormatting::IncrementNumberRounder rounder;
        rounder.Increment(1);
        rounder.RoundingAlgorithm(Windows::Globalization::NumberFormatting::RoundingAlgorithm::RoundHalfUp);
        formatter.NumberRounder(rounder);
        command.delay.NumberFormatter(formatter);
        command.delay.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Inline);
        command.delay.SmallChange(100);
        command.delay.Minimum(0);
        command.delay.Maximum(static_cast<double>((std::numeric_limits<int>::max)()));
        command.delay.Width(120);
        if (!std::isfinite(command.delay.Value()))
        {
            command.delay.Value(0);
        }
        row.Children().Append(command.delay);

        Button executeButton;
        executeButton.Content(SymbolIcon(Symbol::Play));
        executeButton.Tag(row);
        executeButton.Click({ this, &MainWindow::ExecuteCommand_Click });
        row.Children().Append(executeButton);

        Button removeButton;
        removeButton.Content(SymbolIcon(Symbol::Remove));
        removeButton.Tag(row);
        removeButton.Click({ this, &MainWindow::RemoveCommand_Click });
        row.Children().Append(removeButton);

        CommandInputsPanel().Children().Append(row);
    }

    fire_and_forget MainWindow::ChooseIcon_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();
        auto iconButton = sender.as<Button>();

        ContentDialog dialog;
        dialog.Title(box_value(hstring{ L"Choose an icon" }));
        dialog.CloseButtonText(L"Cancel");
        dialog.XamlRoot(MainPivot().XamlRoot());

        StackPanel pickerContent;
        pickerContent.Spacing(12);
        GridView iconPicker;
        iconPicker.Width(320);
        iconPicker.MaxHeight(360);
        iconPicker.SelectionMode(ListViewSelectionMode::None);
        for (uint32_t index = 0; index < CommandIconOptionCount; ++index)
        {
            Button optionButton;
            optionButton.Width(44);
            optionButton.Height(44);
            optionButton.Content(SymbolIcon(CommandIconOptions[index].symbol));
            ToolTipService::SetToolTip(optionButton, box_value(hstring{ CommandIconOptions[index].name }));
            optionButton.Click([this, dialog, iconButton, index](IInspectable const&, RoutedEventArgs const&)
            {
                iconButton.Content(SymbolIcon(CommandIconOptions[index].symbol));
                UpdateIconSelection(iconButton, index, {});
                dialog.Hide();
            });
            iconPicker.Items().Append(optionButton);
        }
        pickerContent.Children().Append(iconPicker);

        Button chooseImageButton;
        chooseImageButton.Content(box_value(hstring{ L"Choose an image" }));
        chooseImageButton.HorizontalAlignment(HorizontalAlignment::Stretch);
        chooseImageButton.Click([this, dialog, iconButton](IInspectable const&, RoutedEventArgs const&)
        {
            ChooseCommandImageAsync(iconButton, dialog);
        });
        pickerContent.Children().Append(chooseImageButton);

        dialog.Content(pickerContent);
        co_await dialog.ShowAsync();
    }

    fire_and_forget MainWindow::ChooseCommandImageAsync(Button iconButton, ContentDialog dialog)
    {
        auto lifetime = get_strong();
        try
        {
            Windows::Storage::Pickers::FileOpenPicker picker;
            picker.ViewMode(Windows::Storage::Pickers::PickerViewMode::Thumbnail);
            picker.SuggestedStartLocation(Windows::Storage::Pickers::PickerLocationId::PicturesLibrary);
            picker.FileTypeFilter().Append(L".png");
            picker.FileTypeFilter().Append(L".jpg");
            picker.FileTypeFilter().Append(L".jpeg");
            picker.FileTypeFilter().Append(L".bmp");
            picker.FileTypeFilter().Append(L".gif");
            picker.as<::IInitializeWithWindow>()->Initialize(m_windowHandle);

            auto selectedFile = co_await picker.PickSingleFileAsync();
            if (!selectedFile)
            {
                co_return;
            }

            auto imagePath = std::wstring(selectedFile.Path());
            auto bitmap = co_await LoadImageBitmapAsync(imagePath);
            Image commandImage;
            commandImage.Width(24);
            commandImage.Height(24);
            commandImage.Stretch(Media::Stretch::Uniform);
            commandImage.Source(bitmap);
            iconButton.Content(commandImage);
            UpdateIconSelection(iconButton, DefaultCommandIconIndex, std::move(imagePath));
            dialog.Hide();
        }
        catch (hresult_error const& error)
        {
            dialog.Hide();
            ShowMessageAsync(L"Image selection failed", error.message());
        }
        catch (std::exception const& error)
        {
            dialog.Hide();
            ShowMessageAsync(L"Image selection failed", to_hstring(error.what()));
        }
    }

    Windows::Foundation::IAsyncOperation<BitmapImage> MainWindow::LoadImageBitmapAsync(std::wstring path)
    {
        auto file = co_await Windows::Storage::StorageFile::GetFileFromPathAsync(hstring{ path });
        auto stream = co_await file.OpenAsync(Windows::Storage::FileAccessMode::Read);
        BitmapImage bitmap;
        co_await bitmap.SetSourceAsync(stream);
        co_return bitmap;
    }

    fire_and_forget MainWindow::DisplayCommandImageAsync(Image image, std::wstring path)
    {
        auto lifetime = get_strong();
        try
        {
            image.Source(co_await LoadImageBitmapAsync(std::move(path)));
        }
        catch (hresult_error const& error)
        {
            ShowMessageAsync(L"Image loading failed", error.message());
        }
    }

    void MainWindow::UpdateIconSelection(Button const& iconButton, uint32_t iconIndex, std::wstring imagePath)
    {
        for (auto& profile : m_profileIcons)
        {
            if (profile.second.button == iconButton)
            {
                profile.second.iconIndex = iconIndex;
                profile.second.imagePath = std::move(imagePath);
                return;
            }
        }

    }

    fire_and_forget MainWindow::LaunchProfile_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();
        auto profilePath = std::filesystem::path(std::wstring(unbox_value<hstring>(sender.as<Button>().Tag())));

        try
        {
            std::ifstream input(profilePath);
            if (!input)
            {
                throw std::runtime_error("Could not open the selected profile file");
            }

            std::string line;
            if (!std::getline(input, line))
            {
                if (input.bad())
                {
                    throw std::runtime_error("Could not read the selected profile file");
                }
                co_return;
            }

            std::wstring batchCommand;
            bool keepConsoleOpen = false;
            while (std::getline(input, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                if (std::all_of(line.begin(), line.end(), [](unsigned char character)
                {
                    return std::isspace(character) != 0;
                }) || std::string_view(line).starts_with("@profile;"))
                {
                    continue;
                }

                auto profileCommand = ParseProfileCommand(line);
                if (std::all_of(profileCommand.command.begin(), profileCommand.command.end(), [](wchar_t character)
                {
                    return std::iswspace(character) != 0;
                }))
                {
                    continue;
                }
                keepConsoleOpen = keepConsoleOpen || IsPersistentTerminalCommand(profileCommand.command);
                if (!batchCommand.empty())
                {
                    batchCommand += L"; ";
                }
                batchCommand += BuildPowerShellCommand(profileCommand);
            }

            if (input.bad())
            {
                throw std::runtime_error("Could not read the selected profile file");
            }
            if (batchCommand.empty())
            {
                co_return;
            }

            LaunchPowerShellCommand(batchCommand, keepConsoleOpen);
        }
        catch (std::exception const& error)
        {
            ShowMessageAsync(L"Profile launch failed", to_hstring(error.what()));
        }
    }

    fire_and_forget MainWindow::ExecuteCommand_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();
        auto row = sender.as<Button>().Tag().as<StackPanel>();
        auto command = row.Children().GetAt(0).as<TextBox>();
        auto arguments = row.Children().GetAt(1).as<TextBox>();
        auto delay = row.Children().GetAt(2).as<NumberBox>();
        auto delayMilliseconds = static_cast<int>(std::llround(delay.Value()));
        co_await ConfirmAndLaunchCommandAsync(std::wstring(command.Text()), std::wstring(arguments.Text()), delayMilliseconds);
    }

    Windows::Foundation::IAsyncOperation<bool> MainWindow::ConfirmAndLaunchCommandAsync(std::wstring commandValue, std::wstring argumentsValue, int delayMilliseconds)
    {
        auto lifetime = get_strong();
        if (std::all_of(commandValue.begin(), commandValue.end(), [](wchar_t character)
        {
            return std::iswspace(character) != 0;
        }))
        {
            co_return true;
        }

        auto keepConsoleOpen = IsPersistentTerminalCommand(commandValue);
        auto commandText = BuildPowerShellCommand(ProfileCommand{ std::move(commandValue), std::move(argumentsValue), delayMilliseconds });

        StackPanel dialogContent;
        dialogContent.Spacing(8);
        TextBlock warning;
        warning.Text(L"Run this command in a new PowerShell window? It will run with this application's permissions.");
        warning.TextWrapping(TextWrapping::Wrap);
        dialogContent.Children().Append(warning);

        TextBlock commandPreview;
        commandPreview.Text(hstring{ commandText });
        commandPreview.TextWrapping(TextWrapping::Wrap);
        dialogContent.Children().Append(commandPreview);

        ContentDialog confirmation;
        confirmation.Title(box_value(L"Confirm PowerShell command"));
        confirmation.Content(dialogContent);
        confirmation.PrimaryButtonText(L"Run");
        confirmation.CloseButtonText(L"Cancel");
        confirmation.DefaultButton(ContentDialogButton::Close);
        confirmation.XamlRoot(ProfileComboBox().XamlRoot());

        if (co_await confirmation.ShowAsync() != ContentDialogResult::Primary)
        {
            co_return false;
        }

        try
        {
            LaunchPowerShellCommand(commandText, keepConsoleOpen);
            co_return true;
        }
        catch (std::system_error const& error)
        {
            ShowMessageAsync(L"PowerShell launch failed", to_hstring(error.what()));
            co_return false;
        }
    }

    void MainWindow::RemoveCommand_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto row = sender.as<Button>().Tag().as<StackPanel>();
        auto command = row.Tag().as<TextBox>();
        auto selectedItem = ProfileComboBox().SelectedItem();
        if (selectedItem)
        {
            auto profileName = unbox_value<hstring>(selectedItem.as<ComboBoxItem>().Content());
            auto& commands = m_profileCommands[std::wstring(profileName)];
            commands.erase(std::remove_if(commands.begin(), commands.end(), [&command](CommandRow const& row)
            {
                return row.command == command;
            }), commands.end());
        }

        uint32_t rowIndex = 0;
        if (CommandInputsPanel().Children().IndexOf(row, rowIndex))
        {
            CommandInputsPanel().Children().RemoveAt(rowIndex);
        }
    }

    void MainWindow::SaveButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto selectedItem = ProfileComboBox().SelectedItem();
        if (!selectedItem)
        {
            ShowMessageAsync(L"Select a profile", L"Choose a profile before saving commands.");
            return;
        }

        auto profileName = unbox_value<hstring>(selectedItem.as<ComboBoxItem>().Content());
        auto profileKey = std::wstring(profileName);
        auto fileName = profileKey;
        fileName.erase(std::remove(fileName.begin(), fileName.end(), L' '), fileName.end());

        try
        {
            std::vector<wchar_t> executablePathBuffer(32768);
            auto pathLength = GetModuleFileNameW(nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
            if (pathLength == 0)
            {
                throw std::system_error(GetLastError(), std::system_category(), "Could not determine the application directory");
            }
            if (pathLength >= executablePathBuffer.size())
            {
                throw std::runtime_error("The application path is too long");
            }

            auto executablePath = std::filesystem::path(std::wstring(executablePathBuffer.data(), pathLength));
            auto targetDirectory = executablePath.parent_path() / ProfileDirectoryName;
            std::filesystem::create_directories(targetDirectory);
            auto targetPath = targetDirectory / (fileName + L".txt");

            std::ofstream output(targetPath, std::ios::binary | std::ios::trunc);
            if (!output)
            {
                throw std::runtime_error("Could not open the profile file for writing");
            }

            output << to_string(m_profileDescriptions[profileKey].Text());
            auto const& profileIcon = m_profileIcons[profileKey];
            output << "\n@profile;";
            if (profileIcon.imagePath.empty())
            {
                output << "icon:" << profileIcon.iconIndex;
            }
            else
            {
                output << "image:" << EncodeProfileImagePath(profileIcon.imagePath);
            }
            auto const& commands = m_profileCommands[profileKey];
            for (auto const& command : commands)
            {
                auto commandValue = std::wstring(command.command.Text());
                auto argumentsValue = std::wstring(command.arguments.Text());
                auto delayValue = command.delay.Value();
                if (!std::isfinite(delayValue) || delayValue < 0)
                {
                    throw std::runtime_error("Command delay must be a non-negative integer");
                }
                auto delayMilliseconds = static_cast<long long>(std::llround(delayValue));
                auto [resolvedCommand, resolvedArguments] = ResolveCommandAndArguments(commandValue, argumentsValue);
                output << '\n' << to_string(resolvedCommand)
                    << ';' << to_string(resolvedArguments) << ';' << delayMilliseconds << ';';
                if (command.imagePath.empty())
                {
                    output << command.iconIndex;
                }
                else
                {
                    output << "image:" << EncodeProfileImagePath(command.imagePath);
                }
            }

            if (!output)
            {
                throw std::runtime_error("Could not write the profile file");
            }

            ShowMessageAsync(L"Profile saved", hstring{ L"Commands saved to " + targetPath.wstring() });
        }
        catch (std::exception const& error)
        {
            ShowMessageAsync(L"Save failed", to_hstring(error.what()));
        }
    }

    fire_and_forget MainWindow::ShowMessageAsync(hstring title, hstring message)
    {
        ContentDialog dialog;
        dialog.Title(box_value(title));
        dialog.Content(box_value(message));
        dialog.CloseButtonText(L"OK");
        auto xamlRoot = MainPivot().XamlRoot();
        if (!xamlRoot)
        {
            co_return;
        }

        dialog.XamlRoot(xamlRoot);
        co_await dialog.ShowAsync();
    }
}

