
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

    ensureBlankIfEmpty();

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
            for (auto &session : mSessions)
                session->videoStreamInfo().setImageSampleType(getAppConfigure().imageSampleType);
        },
        [](void *val) { *(int *)val = getAppConfigure().imageSampleType; });

    addMenu({"Menu", "Open File"},
            [this]()
            {
                vector<FilterSpec> filter = {
                    {"*.mp4;*.MP4", "Mp4"}
                };
                string initDir = mLastOpenDir;
                if (!initDir.empty())
                    Z_INFO("initDir: {}\n", initDir);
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
                    mPendingFiles.push_back(filePath);
                }
            });

    addMenu({"Menu", "Clear"}, [this]() { clearAllSessions(); });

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

Mp4FileSession *Mp4ParserApp::activeSession()
{
    if (mActiveSession >= mSessions.size())
        return nullptr;
    return mSessions[mActiveSession].get();
}

void Mp4ParserApp::removeEmptySessions()
{
    for (size_t i = mSessions.size(); i-- > 0;)
    {
        if (!mSessions[i]->isEmpty())
            continue;
        mSessions.erase(mSessions.begin() + (std::ptrdiff_t)i);
        if (mActiveSession > i)
            --mActiveSession;
        else if (mActiveSession >= mSessions.size() && !mSessions.empty())
            mActiveSession = mSessions.size() - 1;
    }
    if (mSessions.empty())
        mActiveSession = 0;
}

void Mp4ParserApp::ensureBlankIfEmpty()
{
    if (!mSessions.empty())
        return;
    mSessions.push_back(std::make_unique<Mp4FileSession>());
    mActiveSession  = 0;
    mForceSelectTab = true;
}

void Mp4ParserApp::clearAllSessions()
{
    mSessions.clear();
    mActiveSession  = 0;
    mForceSelectTab = true;
    ensureBlankIfEmpty();
    setApplicationTitle(mApplicationName);
    setStatus("");
    setStatusProgressBar(false);
}

void Mp4ParserApp::closeSessionAt(size_t index)
{
    if (index >= mSessions.size())
        return;

    // Sole blank tab cannot be closed.
    if (mSessions.size() == 1 && mSessions[0]->isEmpty())
        return;

    mSessions.erase(mSessions.begin() + (std::ptrdiff_t)index);
    if (mActiveSession > index)
        --mActiveSession;
    else if (mActiveSession >= mSessions.size())
        mActiveSession = mSessions.empty() ? 0 : mSessions.size() - 1;

    ensureBlankIfEmpty();
    mForceSelectTab = true;
}

static string normalizeFilePathKey(const string &path)
{
    if (path.empty())
        return {};

    std::error_code ec;
    fs::path        p(path);
    if (!fs::exists(p, ec))
        p = fs::path(utf8ToLocal(path));

    fs::path canon = fs::weakly_canonical(p, ec);
    if (!ec)
        p = canon;
    else
    {
        fs::path abs = fs::absolute(p, ec);
        if (!ec)
            p = abs;
    }
    return p.lexically_normal().generic_string();
}

static bool sessionMatchesFile(Mp4FileSession &session, const string &file)
{
    const string key = normalizeFilePathKey(file);
    if (key.empty())
        return false;

    auto &pd = session.parseData();
    if (!pd.toParseFilePath.empty() && normalizeFilePathKey(pd.toParseFilePath) == key)
        return true;
    if (!pd.curFilePath.empty() && normalizeFilePathKey(pd.curFilePath) == key)
        return true;
    return false;
}

void Mp4ParserApp::openFiles(const std::vector<std::string> &files)
{
    if (files.empty())
        return;

    removeEmptySessions();

    for (const auto &file : files)
    {
        fs::path filePath(utf8ToLocal(file));
        if (fs::exists(filePath))
            mLastOpenDir = filePath.parent_path().string();
        else if (filePath.has_parent_path())
            mLastOpenDir = filePath.parent_path().string();

        size_t existing = mSessions.size();
        for (size_t i = 0; i < mSessions.size(); ++i)
        {
            if (sessionMatchesFile(*mSessions[i], file))
            {
                existing = i;
                break;
            }
        }
        if (existing < mSessions.size())
        {
            mActiveSession = existing;
            continue;
        }

        auto session = std::make_unique<Mp4FileSession>();
        session->startParse(file);
        mSessions.push_back(std::move(session));
        mActiveSession = mSessions.size() - 1;
    }

    mForceSelectTab = true;
}

void Mp4ParserApp::transferCmdArgs(std::vector<std::string> &args)
{
    if (args.size() > 1)
    {
        vector<string> files;
        for (size_t i = 1; i < args.size(); ++i)
            files.push_back(args[i]);
        openFiles(files);
    }
}

void Mp4ParserApp::dropFile(const vector<string> &filesPath)
{
    if (filesPath.empty())
        return;
    mPendingFiles.insert(mPendingFiles.end(), filesPath.begin(), filesPath.end());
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
            for (auto &session : mSessions)
                session->parseData().recreateDecoder();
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
                                  for (auto &session : mSessions)
                                      session->videoStreamInfo().setImageSampleType(getAppConfigure().imageSampleType);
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

    if (!mPendingFiles.empty())
    {
        openFiles(mPendingFiles);
        mPendingFiles.clear();
    }

    ensureBlankIfEmpty();

    // Background parse progress for inactive tabs.
    for (size_t i = 0; i < mSessions.size(); ++i)
    {
        if (i != mActiveSession)
            mSessions[i]->tick();
    }

    vector<size_t> closeList;
    // Capture before the loop: BeginTabItem on the previously-selected tab would otherwise
    // overwrite mActiveSession and skip SetSelected for the intended tab.
    const size_t   forcedSelect = mForceSelectTab ? mActiveSession : (size_t)-1;
    if (ImGui::BeginTabBar("FileSessions", ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_Reorderable
                                               | ImGuiTabBarFlags_AutoSelectNewTabs))
    {
        for (size_t i = 0; i < mSessions.size(); ++i)
        {
            bool  open      = true;
            // Only the sole blank tab has no close button.
            bool  soleBlank = mSessions.size() == 1 && mSessions[i]->isEmpty();
            bool *pOpen     = soleBlank ? nullptr : &open;

            ImGuiTabItemFlags flags = 0;
            if (i == forcedSelect)
                flags |= ImGuiTabItemFlags_SetSelected;

            string label = mSessions[i]->tabLabel();
            if (ImGui::BeginTabItem(label.c_str(), pOpen, flags))
            {
                mActiveSession = i;
                // On the force-select frame, an earlier still-selected tab may also return true
                // before SetSelected is applied to the target; only render the intended one.
                if (forcedSelect == (size_t)-1 || i == forcedSelect)
                {
                    mSessions[i]->tick();
                    mSessions[i]->applyAppStatusBar(*this);
                    if (mSessions[i]->isEmpty())
                        setApplicationTitle(mApplicationName);
                    else
                        setApplicationTitle(mSessions[i]->displayName());
                    mSessions[i]->render();
                }
                ImGui::EndTabItem();
            }

            if (pOpen && !open)
                closeList.push_back(i);
        }
        ImGui::EndTabBar();
    }
    mForceSelectTab = false;

    for (auto it = closeList.rbegin(); it != closeList.rend(); ++it)
        closeSessionAt(*it);

    if (!activeSession())
    {
        setStatus("");
        setStatusProgressBar(false);
        setApplicationTitle(mApplicationName);
    }

    return justClosed();
}

void Mp4ParserApp::exitInternal()
{
    mSessions.clear();
}

void *Mp4ParserApp::getIconHandle()
{
#ifdef _WIN32
    return (void *)LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_ICON1));
#else
    return nullptr;
#endif
}
