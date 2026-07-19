// nbase-app entry point
#include "app_controller.h"

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/,
                       LPWSTR /*lpCmdLine*/, int nCmdShow) {
    nbase::AppController app;
    
    if (!app.initialize(hInstance, nCmdShow)) {
        MessageBoxW(nullptr, L"Failed to initialize application", L"Error", MB_ICONERROR);
        return 1;
    }

    return app.run();
}
