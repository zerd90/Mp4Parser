#ifndef _MP4_PARSER_GUI_H_
#define _MP4_PARSER_GUI_H_

#include <memory>
#include <string>
#include <vector>

#include "ImGuiApplication.h"
#include "Mp4FileSession.h"

class Mp4ParserApp : public ImGui::ImGuiApplication
{
public:
    Mp4ParserApp();

    ~Mp4ParserApp();

    virtual void transferCmdArgs(std::vector<std::string> &args) override;
    virtual void dropFile(const std::vector<std::string> &filesPath) override;

    virtual void presetInternal() override;
    virtual bool renderUI() override;
    void         exitInternal() override;
    void        *getIconHandle() override;

protected:
    void initSettingsWindowInternal() override;

private:
    void            openFiles(const std::vector<std::string> &files);
    void            clearAllSessions();
    void            removeEmptySessions();
    void            ensureBlankIfEmpty();
    void            closeSessionAt(size_t index);
    Mp4FileSession *activeSession();

private:
    std::vector<std::string>                     mPendingFiles;
    std::vector<std::unique_ptr<Mp4FileSession>> mSessions;
    size_t                                       mActiveSession  = 0;
    bool                                         mForceSelectTab = false;
    std::string                                  mLastOpenDir;

    std::vector<std::pair<int, std::string>> mHWTypeItems = {
        {-1, "Off" },
        {0,  "Auto"},
    };
    bool           mIsHWTypesChecked = false;
    AVHWDeviceType mHWTypesChecked   = AV_HWDEVICE_TYPE_NONE;
};

bool isItemClicked(IMGUI_MOUSE_BUTTON *button = nullptr);

#endif
