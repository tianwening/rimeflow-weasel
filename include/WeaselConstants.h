#pragma once

#ifdef RIMEFLOW_BUILD
#define WEASEL_CODE_NAME "RimeFlow"
#define WEASEL_PRODUCT_KEY "RimeFlow"
#define WEASEL_PRODUCT_KEY_W L"RimeFlow"
#define WEASEL_SERVER_FILE L"RimeFlowServer.exe"
#define WEASEL_START_COMMAND WEASEL_SERVER_FILE
#define WEASEL_IME_FILE L"rimeflow"
#define WEASEL_IME_DLL "rimeflow.dll"
#define WEASEL_USER_DATA L"%AppData%\\RimeFlow"
#define WEASEL_RIME_APP "rime.rimeflow"
#define WEASEL_IPC_WINDOW L"RimeFlowIPCWindow_1.0"
#define WEASEL_IPC_PIPE_NAME L"RimeFlowNamedPipe"
#define WEASEL_INSTANCE_MUTEX L"RimeFlowServer-"
#define WEASEL_DEPLOY_MUTEX L"RimeFlowDeployerMutex"
#define WEASEL_DEPLOY_EXCLUSIVE_MUTEX L"RimeFlowDeployerExclusiveMutex"
#define WEASEL_SERVICE_NAME L"RimeFlowInputService"
#else
#define WEASEL_CODE_NAME "Weasel"
#define WEASEL_PRODUCT_KEY "Weasel"
#define WEASEL_PRODUCT_KEY_W L"Weasel"
#define WEASEL_SERVER_FILE L"WeaselServer.exe"
#define WEASEL_START_COMMAND L"start_service.bat"
#define WEASEL_IME_FILE L"weasel"
#define WEASEL_IME_DLL "weasel.dll"
#define WEASEL_USER_DATA L"%AppData%\\Rime"
#define WEASEL_RIME_APP "rime.weasel"
#define WEASEL_IPC_WINDOW L"WeaselIPCWindow_1.0"
#define WEASEL_IPC_PIPE_NAME L"WeaselNamedPipe"
#define WEASEL_INSTANCE_MUTEX L"(WEASEL)Furandōru-Sukāretto-"
#define WEASEL_DEPLOY_MUTEX L"WeaselDeployerMutex"
#define WEASEL_DEPLOY_EXCLUSIVE_MUTEX L"WeaselDeployerExclusiveMutex"
#define WEASEL_SERVICE_NAME L"WeaselInputService"
#endif

#define WEASEL_REG_KEY L"Software\\Rime\\" WEASEL_PRODUCT_KEY_W
#define WEASEL_REG_KEY_32 L"Software\\WOW6432Node\\Rime\\" WEASEL_PRODUCT_KEY_W
#define WEASEL_UPDATES_KEY "Software\\Rime\\" WEASEL_PRODUCT_KEY "\\Updates"
#define WEASEL_LOG_PATH L"%TEMP%\\" WEASEL_RIME_APP
#define RIME_REG_KEY L"Software\\Rime"

#define STRINGIZE(x) #x
#define VERSION_STR(x) STRINGIZE(x)
#define WEASEL_VERSION VERSION_STR(VERSION_MAJOR.VERSION_MINOR.VERSION_PATCH)
#define WEASEL_PRODUCT_VERSION VERSION_STR(PRODUCT_VERSION)
