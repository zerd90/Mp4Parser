
#include <string>
#include <vector>
#include <memory>
#include <filesystem>

#include "logger.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include "ImGuiApplication.h"
#include "ImGuiTools.h"
#include "ImGuiCommonTools.h"

#include "Mp4Parser.h"
#include "Mp4Parse.h"
#include "AppConfigure.h"
#ifdef _WIN32
    #include "resource.h"
#endif

using std::string;
using std::vector;
using namespace ImGui;

namespace fs = std::filesystem;

// red
#define ERR_COLOR ImColor(255, 0, 0, 255)

#define IMPORTANT_ERR(fmt, ...)                                     \
    do                                                              \
    {                                                               \
        char impBuffer[1024];                                       \
        snprintf(impBuffer, sizeof(impBuffer), fmt, ##__VA_ARGS__); \
        string status = impBuffer;                                  \
        while (status.back() == '\n' || status.back() == '\r')      \
            status.pop_back();                                      \
        gUserApp->setStatus(status, ERR_COLOR);                     \
    } while (0)

Mp4ParserApp gMp4ParserApp;

Mp4ParserApp::Mp4ParserApp()
{
#if defined(_DEBUG) || defined(DEBUG)
    openDebugWindow();
#endif
    Log::set_log_level(LOG_LEVEL_INFO);

    enableStatusBar(true);

    mFileSession = std::make_unique<Mp4FileSession>();

    addSetting(
        SettingValue::SettingBool, "ShowInHex", [](const void *val) { getAppConfigure().needShowInHex = *(bool *)val; },
        [](void *val) { *(bool *)val = getAppConfigure().needShowInHex; });
    addSetting(
        SettingValue::SettingBool, "Logarithmic Axis", [](const void *val) { getAppConfigure().logarithmicAxis = *(bool *)val; },
        [](void *val) { *(bool *)val = getAppConfigure().logarithmicAxis; });
    addSetting(
        SettingValue::SettingInt, "Hardware Decode First", [](const void *val)
        { getAppConfigure().hardwareDecode = *(int *)val; }, [](void *val) { *(int *)val = getAppConfigure().hardwareDecode; });
    addSetting(
        SettingValue::SettingBool, "Show Debug Log", [](const void *val) { getAppConfigure().needShowDebugLog = *(bool *)val; },
        [](void *val) { *(bool *)val = getAppConfigure().needShowDebugLog; });
    addSetting(
        SettingValue::SettingBool, "Show Wrapped Data", [](const void *val) { getAppConfigure().showWrappedData = *(bool *)val; },
        [](void *val) { *(bool *)val = getAppConfigure().showWrappedData; });
    addSetting(
        SettingValue::SettingBool, "Show Raw Frame Type",
        [](const void *val) { getAppConfigure().showRawFrameType = *(bool *)val; },
        [](void *val) { *(bool *)val = getAppConfigure().showRawFrameType; });
    addSetting(
        SettingValue::SettingInt, "Play Frame Rate", [](const void *val) { getAppConfigure().playFrameRate = *(int *)val; },
        [](void *val) { *(int *)val = getAppConfigure().playFrameRate; });
    addSetting(
        SettingValue::SettingInt, "Play I Frame Rate", [](const void *val) { getAppConfigure().playIFrameRate = *(int *)val; },
        [](void *val) { *(int *)val = getAppConfigure().playIFrameRate; });
    addSetting(
        SettingValue::SettingBool, "Show Frame Info", [](const void *val) { getAppConfigure().showFrameInfo = *(bool *)val; },
        [](void *val) { *(bool *)val = getAppConfigure().showFrameInfo; });
    addSetting(
        ImGui::SettingValue::SettingStr, "Save Frame Path",
        [](const void *val) { getAppConfigure().saveFramePath = (char *)val; },
        [](void *val) { *(const char **)val = getAppConfigure().saveFramePath.c_str(); });
    addSetting(
        SettingValue::SettingInt, "Action On End Playing",
        [](const void *val) { getAppConfigure().playStrategy = (AppConfigures::PlayStrategy) * (int *)val; },
        [](void *val) { *(int *)val = getAppConfigure().playStrategy; });
    addSetting(
        SettingValue::SettingInt, "Image Sample Method",
        [this](const void *val)
        {
            int sampleType = *(int *)val;
            if (INVALID_SAMPLE_TYPE(sampleType))
            {
                sampleType = ImGuiImageSampleType_Linear;
            }
            getAppConfigure().imageSampleType = (ImGuiImageSampleType)sampleType;
            if (mFileSession)
                mFileSession->videoStreamInfo().setImageSampleType(getAppConfigure().imageSampleType);
        },
        [](void *val) { *(int *)val = getAppConfigure().imageSampleType; });

    addMenu({"Menu", "Open File"},
            [this]()
            {
                vector<FilterSpec> filter = {
                    {"*.mp4;*.MP4", "Mp4"}
                };
                string initDir;
                if (mFileSession && !mFileSession->curFilePath().empty())
                {
                    fs::path filePath(utf8ToLocal(mFileSession->curFilePath()));
                    if (fs::exists(filePath))
                    {
                        initDir = filePath.parent_path().string();
                        Z_INFO("initDir: {}\n", initDir);
                    }
                }
                string filePath = selectFile(filter, initDir);
                if (filePath.empty())
                {
                    auto err = getLastError();
                    if (!err.empty())
                    {
                        IMPORTANT_ERR("Get Open File Fail: %s", err.c_str());
                    }
                }
                else
                {
                    Z_INFO("Selected filename {}\n", filePath);
                    mToParseFile = filePath;
                }
            });

    addMenu({"Menu", "Reset"},
            [this]()
            {
                if (mFileSession)
                    mFileSession->reset();
            });

    if (!getAppConfigure().saveFramePath.empty())
    {
        std::error_code ec;
        fs::path        path(getAppConfigure().saveFramePath);
        if (!fs::exists(path, ec))
        {
            if (!fs::create_directories(path, ec))
            {
                SET_APPLICATION_STATUS("Create Save Path %s Fail: %s", path.string().c_str(), ec.message().c_str());
                getAppConfigure().saveFramePath.clear();
            }
        }
    }

    if (getAppConfigure().saveFramePath.empty())
    {
        string path = getSystemPictureFolder();
        if (!path.empty())
        {
            getAppConfigure().saveFramePath = path;
            Z_INFO("Save Frame Path: {}\n", path);
        }
    }
}

Mp4ParserApp::~Mp4ParserApp() {}

void Mp4ParserApp::openFile(const std::string &file)
{
    if (!mFileSession)
        mFileSession = std::make_unique<Mp4FileSession>();
    mFileSession->startParse(file);
}

void Mp4ParserApp::transferCmdArgs(std::vector<std::string> &args)
{
    if (args.size() > 1)
    {
        openFile(args[1]);
    }
}

void Mp4ParserApp::dropFile(const vector<string> &filesPath)
{
    if (filesPath.empty())
        return;
    mToParseFile = filesPath[0];
}

void Mp4ParserApp::presetInternal()
{
    mWindowRect      = {100, 100, 640, 480};
    mApplicationName = "Mp4 Parser";
    ImGuiIO &io      = ImGui::GetIO();
    if (!(io.ConfigFlags & ImGuiConfigFlags_DockingEnable))
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    // Parse library log callback is global; set once at app start.
    setMp4ParseLogCallback(
        [&](MP4_LOG_LEVEL_E logLevel, const char *str)
        {
            string tmpStr = str;
            if (tmpStr.back() != '\n')
                tmpStr.append("\n");

            switch (logLevel)
            {
                case MP4_LOG_LEVEL_ERR:
                {
                    string status = tmpStr;
                    while (status.back() == '\n' || status.back() == '\r')
                        status.pop_back();
                    gUserApp->setStatus(status);
                    tmpStr = gColorStrMap[ColorRed] + tmpStr + gColorStrMap[ColorNone];
                    break;
                }
                case MP4_LOG_LEVEL_WARN:
                    tmpStr = gColorStrMap[ColorYellow] + tmpStr + gColorStrMap[ColorNone];
                    break;
                case MP4_LOG_LEVEL_INFO:
                    tmpStr = gColorStrMap[ColorGreen] + tmpStr + gColorStrMap[ColorNone];
                    break;
                default:
                case MP4_LOG_LEVEL_DBG:
                    if (!getAppConfigure().needShowDebugLog)
                        return;
                    break;
            }

            addLog(tmpStr);
        });

    Z_INFO("ffmpeg version: {}\n", av_version_info());

    setTitle(mApplicationName);
}

void Mp4ParserApp::initSettingsWindowInternal()
{
    addSettingWindowItemBool({"General"}, "Show Offset/Size in Hex", &getAppConfigure().needShowInHex);
    addSettingWindowItemBool({"General"}, "Binary View", &getAppConfigure().showBoxBinaryData);
    addSettingWindowItemBool({"General"}, "Logarithmic Axis", &getAppConfigure().logarithmicAxis);

    vector<string> category = {"General"};
    addSettingWindowItemCombo(
        category, "Hardware Decode", &getAppConfigure().hardwareDecode,
        [this](std::map<ComboTag, string> &items)
        {
            items.clear();
            items.insert(mHWTypeItems.begin(), mHWTypeItems.end());
        },
        [this]()
        {
            if (mFileSession)
                mFileSession->parseData().recreateDecoder();
        });
    addSettingWindowItemPath(category, "Save Frame Path", &getAppConfigure().saveFramePath,
                             SettingPathFlags_SelectDir | SettingPathFlags_CreateWhenNotExist);

    addSettingWindowItemCombo(category, "Action On End Playing", (ComboTag *)&getAppConfigure().playStrategy,
                              {
                                  {AppConfigures::RestartOnEnd, "Restart"},
                                  {AppConfigures::StopOnEnd,    "Stop"   },
    });
    addSettingWindowItemCombo(category, "Image Sample Method", (ComboTag *)&getAppConfigure().imageSampleType,
                              {
                                  {ImGui::ImGuiImageSampleType_Linear,  "Bilinear"   },
                                  {ImGui::ImGuiImageSampleType_Nearest, "Nearest"    },
                                  {ImGui::ImGuiImageSampleType_Area,    "Area Sample"},
    },
                              [this]()
                              {
                                  if (mFileSession)
                                      mFileSession->videoStreamInfo().setImageSampleType(getAppConfigure().imageSampleType);
                              });

    addSettingWindowItemBool({"Info"}, "More Debug Log", &getAppConfigure().needShowDebugLog);
}

bool Mp4ParserApp::renderUI()
{
    if (!mIsHWTypesChecked)
    {
        mHWTypesChecked = av_hwdevice_iterate_types(mHWTypesChecked);
        if (AV_HWDEVICE_TYPE_NONE == mHWTypesChecked)
        {
            mIsHWTypesChecked = true;
            ADD_APPLICATION_LOG("HW Codecs Check Done\n");
        }
        AVBufferRef *hwDeviceCtx = nullptr;
        int          ret         = av_hwdevice_ctx_create(&hwDeviceCtx, mHWTypesChecked, nullptr, nullptr, 0);
        if (0 == ret)
        {
            av_buffer_unref(&hwDeviceCtx);
            mHWTypeItems.push_back({mHWTypesChecked, av_hwdevice_get_type_name(mHWTypesChecked)});
        }
    }

    if (!mToParseFile.empty())
    {
        openFile(mToParseFile);
        mToParseFile.clear();
    }

    if (mFileSession)
    {
        mFileSession->tick();
        mFileSession->applyAppStatusBar(*this);
        mFileSession->render();
    }
    else
    {
        setStatus("");
        setStatusProgressBar(false);
    }

    return justClosed();
}

void Mp4ParserApp::exitInternal()
{
    mFileSession.reset();
}

void *Mp4ParserApp::getIconHandle()
{
#ifdef _WIN32
    return (void *)LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_ICON1));
#else
    return nullptr;
#endif
}
