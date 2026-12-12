#pragma once

#include "MainWindow.g.h"

#include <map>
#include <string>
#include <vector>

namespace winrt::Trab::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow() = default;

        void InitializeComponent();
        void MainPivot_SelectionChanged(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& args);
        void LaunchRefreshContainer_RefreshRequested(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::RefreshRequestedEventArgs const& args);
        void NewProfileButton_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void ProfileComboBox_SelectionChanged(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& args);
        void AddCommandButton_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget LaunchProfile_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget ExecuteCommand_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void RemoveCommand_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void SaveButton_Click(winrt::Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget ShowMessageAsync(winrt::hstring title, winrt::hstring message);

    private:
        winrt::Windows::Foundation::IAsyncOperation<bool> ConfirmAndLaunchCommandAsync(std::wstring commandValue);
        void RefreshLaunchProfiles();
        void AddDescriptionInput(Microsoft::UI::Xaml::Controls::TextBox const& description);
        void AddCommandRow(Microsoft::UI::Xaml::Controls::TextBox const& command);
        std::map<std::wstring, Microsoft::UI::Xaml::Controls::TextBox> m_profileDescriptions;
        std::map<std::wstring, std::vector<Microsoft::UI::Xaml::Controls::TextBox>> m_profileCommands;
        uint32_t m_nextProfileNumber{ 1 };
    };
}

namespace winrt::Trab::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}

