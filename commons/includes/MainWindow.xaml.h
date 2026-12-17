#pragma once

#include "MainWindow.g.h"

#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Graphics.h>
#include <windows.h>
#include <commctrl.h>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace winrt::Trab::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow() = default;

        void InitializeComponent();
        void MainPivot_SelectionChanged(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& args);
        void LaunchProfilesPanel_SizeChanged(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::SizeChangedEventArgs const& args);
        void ThemeToggle_Toggled(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void NewProfileButton_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void ProfileComboBox_SelectionChanged(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& args);
        void AddCommandButton_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget LaunchProfile_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget ExecuteCommand_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void RemoveCommand_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void SaveButton_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget ShowMessageAsync(winrt::hstring title, winrt::hstring message);

    private:
        static LRESULT CALLBACK WindowSubclassProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData);
        void ApplyWindowIcon(Microsoft::UI::Windowing::AppWindow const& appWindow);
        void ApplyInitialWindowBounds(Microsoft::UI::Windowing::AppWindow const& appWindow);
        void UpdateLastWindowBounds();
        void SaveWindowSettings();
        bool AddTrayIcon();
        void RemoveTrayIcon();
        void RestoreFromTray();
        void ShowTrayContextMenu();
        void CloseAllWindows_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::Windows::Foundation::IAsyncOperation<bool> ConfirmAndLaunchCommandAsync(std::wstring commandValue, std::wstring argumentsValue, int delayMilliseconds);
        void RefreshLaunchProfiles();
        void AddDescriptionInput(Microsoft::UI::Xaml::Controls::TextBox const& description, Microsoft::UI::Xaml::Controls::Button const& iconButton);
        winrt::fire_and_forget ChooseIcon_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget ChooseCommandImageAsync(Microsoft::UI::Xaml::Controls::Button iconButton, Microsoft::UI::Xaml::Controls::ContentDialog dialog);
        winrt::Windows::Foundation::IAsyncOperation<Microsoft::UI::Xaml::Media::Imaging::BitmapImage> LoadImageBitmapAsync(std::wstring path);
        winrt::fire_and_forget DisplayCommandImageAsync(Microsoft::UI::Xaml::Controls::Image image, std::wstring path);
        void UpdateIconSelection(Microsoft::UI::Xaml::Controls::Button const& iconButton, uint32_t iconIndex, std::wstring imagePath);
        struct ProfileIconSelection
        {
            Microsoft::UI::Xaml::Controls::Button button;
            uint32_t iconIndex{};
            std::wstring imagePath;
        };
        struct CommandRow
        {
            Microsoft::UI::Xaml::Controls::TextBox command;
            Microsoft::UI::Xaml::Controls::TextBox arguments;
            Microsoft::UI::Xaml::Controls::NumberBox delay;
            uint32_t iconIndex{};
            std::wstring imagePath;
        };
        void AddCommandRow(CommandRow& command);
        std::map<std::wstring, Microsoft::UI::Xaml::Controls::TextBox> m_profileDescriptions;
        std::map<std::wstring, ProfileIconSelection> m_profileIcons;
        std::map<std::wstring, std::vector<CommandRow>> m_profileCommands;
        HWND m_windowHandle{};
        std::optional<winrt::Windows::Graphics::RectInt32> m_lastWindowBounds;
        bool m_trayIconAdded{};
        uint32_t m_nextProfileNumber{ 1 };
    };
}

namespace winrt::Trab::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}

