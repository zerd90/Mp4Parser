#ifndef _MP4_FILE_SESSION_H_
#define _MP4_FILE_SESSION_H_

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ImGuiTools.h"
#include "ImGuiWindow.h"
#include "Mp4ParseData.h"
#include "VideoStreamInfo.h"
#include "ImGuiItem.h"

#define TABLE_FLAGS                                                                                                        \
    (ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Borders \
     | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX)

// One opened MP4 file: parse data + per-file UI.
class Mp4FileSession
{
public:
    Mp4FileSession();
    ~Mp4FileSession();

    uint64_t           sessionId() const { return mSessionId; }
    Mp4ParseData      &parseData() { return *mParseData; }
    VideoStreamInfo   &videoStreamInfo() { return mVideoStreamInfo; }
    const std::string &curFilePath() const { return mParseData->curFilePath; }
    bool               isEmpty() const;
    std::string        displayName() const; // filename or "Untitled"
    std::string        tabLabel() const;    // displayName + ##sessionId for ImGui

    void startParse(const std::string &filePath);
    void reset();
    void tick();   // parse progress / finished state machine
    void render(); // Mp4Info + Video Stream tabs

    // Push latest session status/progress into the application status bar (for active tab).
    void applyAppStatusBar(ImGui::IImGuiWindow &appWindow) const;

private:
    void resetFileInfo();
    void setStatus(const std::string &status, ImU32 color = 0);
    void setParseProgress(bool on, float fraction = 0.f);

    void showMp4InfoTab();

    void ShowTreeNode(BoxInfo *cur_box);
    void ShowBoxesTreeView();
    void ShowTracksTreeView();
    void set_all_open_state(BoxInfo *pBox, bool isClose);

    void ShowInfoItem(uint64_t boxIdx, const std::string &key, const Mp4BoxData &value);
    void ShowInfoView();
    void WrapDatacheckBox();

    std::shared_ptr<BoxInfo> getBoxInfo(const Mp4Box *pBox, int layer, int &boxCount);
    void                     updateSamplesTable();
    void                     updateChunksTable();

    void updateBoxDataTables(const BoxInfo &pBox);
    void updateBoxDataTables(uint64_t boxIdx, const std::string &key, const Mp4BoxData &value);

    void sampleTableClicked(size_t trackIdx, size_t rowIdx, size_t colIdx);
    void chunkTableClicked(size_t trackIdx, size_t rowIdx, size_t colIdx);
    void saveCurrentData(const std::string &fileName, size_t size);

    int updateData(int type, size_t trackIdx, size_t itemIdx);

private:
    static uint64_t sNextSessionId;

    uint64_t                      mSessionId = 0;
    std::string                   mIdSuffix; // "##<sessionId>" for ImGui identity
    std::shared_ptr<Mp4ParseData> mParseData = std::make_shared<Mp4ParseData>();

    ImGuiID mDockId           = 0;
    ImGuiID mDockIdLeft       = 0;
    ImGuiID mDockIdRight      = 0;
    bool    mInitialFocusDone = false;

    ImGui::IImGuiWindow mInfoWindow;

    BoxInfo *mCurrBoxSelect   = nullptr;
    int      mCurrTrackSelect = -1;

    enum
    {
        FOCUS_ON_BOXES  = 0,
        FOCUS_ON_TRACKS = 1,
    } mFocusOn = FOCUS_ON_BOXES;

    bool mFocusChanged = false;

    int  mBoxCount           = 0;
    bool mSomeTreeNodeOpened = false;

    std::shared_ptr<BoxInfo> mVirtFileBox;
    std::vector<BoxInfo *>   mAllBoxes;

    std::map<const Mp4BoxData *, ImGui::ImGuiItemTable> mBoxInfoTables;
    std::vector<ImGui::ImGuiItemTable>                  mSampleDataTables;
    std::vector<ImGui::ImGuiItemTable>                  mChunkDataTables;
    VideoStreamInfo                                     mVideoStreamInfo;

    ImGui::ImGuiBinaryViewer mBoxBinaryViewer = ImGui::ImGuiBinaryViewer("Box Data##Binary", true);
    ImGui::ImGuiBinaryViewer mDataViewer      = ImGui::ImGuiBinaryViewer("Binary Data##Data");
    struct
    {
        std::unique_ptr<uint8_t[]> buffer     = nullptr;
        size_t                     bufferSize = 0;
        size_t                     dataSize   = 0;
        int                        type; // 0: chunk, 1: sample
        size_t                     trackIdx;
        size_t                     itemIdx; //  sample or chunk index
    } mBinaryData;

    std::string mStatusString;
    ImU32       mStatusColor = 0;

    bool  mShowParseProgress = false;
    float mParseProgress     = 0.f;
};

#endif
