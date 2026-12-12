#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"

#include <filesystem>
#include <system_error>
#include <vector>

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace
{
    void InitializeExclusionFile()
    {
        std::vector<wchar_t> executablePathBuffer(32768);
        auto pathLength = GetModuleFileNameW(nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
        if (pathLength == 0 || pathLength >= executablePathBuffer.size())
        {
            throw std::system_error(GetLastError(), std::system_category(), "Could not determine the application directory");
        }

        auto exclusionPath = std::filesystem::path(std::wstring(executablePathBuffer.data(), pathLength)).parent_path() / L"exclude_processes.txt";
        constexpr char defaultProcesses[] =
            "OmApSvcBroker\r\n"
            "powershell\r\n"
            "pwsh\r\n"
            "explorer\r\n"
            "WindowsTerminal\r\n"
            "M365Copilot\r\n"
            "NVIDIA Share\r\n"
            "TextInputHost\r\n"
            "ApplicationFrameHost\r\n"
            "ms-teams\r\n"
            "Nahimic3\r\n"
            "olk\r\n"
            "PowerToys.QuickAccess\r\n"
            "Spotify\r\n"
            "SystemSettings\r\n";

        HANDLE file = CreateFileW(exclusionPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            auto error = GetLastError();
            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
            {
                return;
            }
            throw std::system_error(error, std::system_category(), "Could not create exclude_processes.txt");
        }

        DWORD bytesWritten{};
        auto const bytesToWrite = static_cast<DWORD>(sizeof(defaultProcesses) - 1);
        auto writeSucceeded = WriteFile(file, defaultProcesses, bytesToWrite, &bytesWritten, nullptr);
        auto error = writeSucceeded ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        if (!writeSucceeded || bytesWritten != bytesToWrite)
        {
            throw std::system_error(error == ERROR_SUCCESS ? ERROR_WRITE_FAULT : error, std::system_category(), "Could not write exclude_processes.txt");
        }
    }
}

namespace winrt::Trab::implementation
{
    App::App()
    {
#if defined _DEBUG && !defined DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            if (IsDebuggerPresent())
            {
                auto errorMessage = e.Message();
                __debugbreak();
            }
        });
#endif
    }

    void App::OnLaunched([[maybe_unused]] LaunchActivatedEventArgs const& e)
    {
        hstring startupError;
        try
        {
            InitializeExclusionFile();
        }
        catch (std::exception const& error)
        {
            startupError = to_hstring(error.what());
        }

        window = make<MainWindow>();
        window.Activate();
        if (!startupError.empty())
        {
            MessageBoxW(nullptr, startupError.c_str(), L"Trab startup failed", MB_OK | MB_ICONERROR);
        }
    }
}

