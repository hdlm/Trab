#pragma once

#include "MainWindow.g.h"

namespace winrt::Trab::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow() = default;

        void InitializeComponent();
    };
}

namespace winrt::Trab::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}

