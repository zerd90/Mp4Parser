
#include <string>
#include <vector>
#include <memory>
#include <filesystem>

#include "logger.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include "ImGuiApplication.h"
#include "ImGuiTools.h"
#include "ImGuiCommonTools.h"
#include "ImGuiItem.h"

#include "Mp4FileSession.h"
#include "AppConfigure.h"

using std::ref;
using std::shared_ptr;
using std::string;
using std::to_string;
using std::unique_ptr;
using std::vector;
using namespace ImGui;

namespace fs = std::filesystem;

// red
#define ERR_COLOR ImColor(255, 0, 0, 255)

// Log-only helpers for free functions. Session UI status goes through Mp4FileSession::setStatus.
#define IMPORTANT_LOG(fmt, ...)                                     \
    do                                                              \
    {                                                               \
        char impBuffer[1024];                                       \
        snprintf(impBuffer, sizeof(impBuffer), fmt, ##__VA_ARGS__); \
        ADD_APPLICATION_LOG("%s", impBuffer);                       \
    } while (0)

#define IMPORTANT_ERR(fmt, ...)                                     \
    do                                                              \
    {                                                               \
        char impBuffer[1024];                                       \
        snprintf(impBuffer, sizeof(impBuffer), fmt, ##__VA_ARGS__); \
        ADD_APPLICATION_LOG("%s", impBuffer);                       \
    } while (0)

std::string getProperFilePathForStatus(const string &fullPath)
{
    return localToUtf8(fs::path(utf8ToLocal(fullPath)).filename().string());
}

void TextCentral(string text)
{
    float win_width  = ImGui::GetWindowSize().x;
    float text_width = ImGui::CalcTextSize(text.c_str()).x;

    // calculate the indentation that centers the text on one line, relative
    // to window left, regardless of the `ImGuiStyleVar_WindowPadding` value
    float text_indentation = (win_width - text_width) * 0.5f;

    // if text is too long to be drawn on one line, `text_indentation` can
    // become too small or even negative, so we check a minimum indentation
    float min_indentation = 20.0f;
    if (text_indentation <= min_indentation)
    {
        text_indentation = min_indentation;
    }

    ImGui::SetCursorPosX(text_indentation);
    ImGui::TextWrapped("%s", text.c_str());
}

bool isItemClicked(IMGUI_MOUSE_BUTTON *button = nullptr)
{
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
    {
        if (button)
            *button = ImGuiMouseButton_Left;
        return true;
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
    {
        if (button)
            *button = ImGuiMouseButton_Right;
        return true;
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Middle))
    {
        if (button)
            *button = ImGuiMouseButton_Middle;
        return true;
    }
    return false;
}
ImS64 getBoxSize(void *boxInfo)
{
    if (!boxInfo)
        return 0;
    auto pBoxInfo = static_cast<BoxInfo *>(boxInfo);
    return pBoxInfo->boxSize;
}
uint8_t getBoxData(ImS64 offset, void *boxInfo)
{
    if (!boxInfo)
        return 0;
    auto pBoxInfo = static_cast<BoxInfo *>(boxInfo);
    if (!pBoxInfo->buffer || offset < pBoxInfo->bufferedOffset || offset >= pBoxInfo->bufferedOffset + pBoxInfo->bufferSize)
    {
        if (!pBoxInfo->buffer)
        {
            pBoxInfo->bufferSize = MIN(pBoxInfo->boxSize, MAX_BUFFERED_SIZE);
            pBoxInfo->buffer     = std::make_unique<uint8_t[]>(pBoxInfo->bufferSize);
        }

        memset(pBoxInfo->buffer.get(), 0, pBoxInfo->bufferSize);

        pBoxInfo->bufferedOffset = MAX(0, offset - pBoxInfo->bufferSize / 2);
        ImS64 loadSize           = MIN(pBoxInfo->boxSize - pBoxInfo->bufferedOffset, pBoxInfo->bufferSize);

        FILE *fp = fopen(pBoxInfo->sourceFilePath.c_str(), "rb");
        if (fp)
        {
            ImS64 seekPos = pBoxInfo->boxPosition + pBoxInfo->bufferedOffset;
            fseek64(fp, seekPos, SEEK_SET);
            Z_INFO("Seek To {}, load {}\n", seekPos, loadSize);
            ImS64 rd = fread(pBoxInfo->buffer.get(), 1, loadSize, fp);
            if (rd != loadSize)
            {
                Z_ERR("Read file error {}, {}, {}\n", seekPos, loadSize, rd);
            }
            fclose(fp);
        }
    }
    return pBoxInfo->buffer[offset - pBoxInfo->bufferedOffset];
}

void SaveBoxData(const string &filePath, void *boxInfo)
{
    if (!boxInfo)
        return;
    auto  pBoxInfo = static_cast<BoxInfo *>(boxInfo);
    FILE *fp       = fopen(filePath.c_str(), "wb");
    if (!fp)
    {
        ADD_APPLICATION_LOG("Open %s error: %s\n", filePath.c_str(), getSystemError().c_str());
        return;
    }
    FILE *srcFp = fopen(pBoxInfo->sourceFilePath.c_str(), "rb");
    if (!srcFp)
    {
        ADD_APPLICATION_LOG("Open %s error: %s\n", pBoxInfo->sourceFilePath.c_str(), getSystemError().c_str());
        fclose(fp);
        return;
    }

    if (!pBoxInfo->buffer)
    {
        pBoxInfo->bufferSize = MIN(MAX_BUFFERED_SIZE, pBoxInfo->boxSize);
        pBoxInfo->buffer     = std::make_unique<uint8_t[]>(pBoxInfo->bufferSize);
    }

    fseek64(srcFp, pBoxInfo->boxPosition, SEEK_SET);

    ImS64 remainSize = pBoxInfo->boxSize;
    while (remainSize > 0)
    {
        ImS64 loadSize = MIN(remainSize, pBoxInfo->bufferSize);
        fread(pBoxInfo->buffer.get(), 1, loadSize, srcFp);
        fwrite(pBoxInfo->buffer.get(), 1, loadSize, fp);
        remainSize -= loadSize;
    }
    fclose(fp);
    fclose(srcFp);
    IMPORTANT_LOG("Save To %s Success\n", localToUtf8(filePath).c_str());
}

void Mp4FileSession::ShowTreeNode(BoxInfo *cur_box)
{
    if (!cur_box)
    {
        Z_ERR("cur_box is nullptr\n");
        return;
    }
    int node_flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;

    bool node_opened = false;

    if (mCurrBoxSelect == cur_box)
        node_flags |= ImGuiTreeNodeFlags_Selected;
    if (cur_box->sub_list.size() == 0)
    {
        node_flags |= (ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
        ImGui::TreeNodeEx((cur_box->box_type + std::to_string(cur_box->box_index)).c_str(), node_flags, "%s",
                          cur_box->box_type.c_str());
    }
    else
    {
        if (BoxInfo::FORCE_OPEN == cur_box->open_state)
        {
            ImGui::SetNextItemOpen(true);
            cur_box->open_state = BoxInfo::OPENED;
        }
        else if (BoxInfo::FORCE_CLOSE == cur_box->open_state)
        {
            ImGui::SetNextItemOpen(false);
            cur_box->open_state = BoxInfo::CLOSED;
        }
        node_opened = ImGui::TreeNodeEx((cur_box->box_type + std::to_string(cur_box->box_index)).c_str(), node_flags, "%s",
                                        cur_box->box_type.c_str());
    }
    if (isItemClicked())
    {
        if (mCurrBoxSelect != cur_box)
            mFocusChanged = true;
        mCurrBoxSelect = cur_box;
        mBoxBinaryViewer.setUserData(cur_box);
        Z_INFO("cur select {}| clicked {} open {}\n", mCurrBoxSelect->box_type, isItemClicked(), node_opened);
    }

    if (node_opened)
    {
        mSomeTreeNodeOpened = true;
        for (auto &sub_box : cur_box->sub_list)
        {
            if (!sub_box)
            {
                Z_WARN("box {} has a null subBox\n", cur_box->box_type);
            }
            ShowTreeNode(sub_box.get());
        }
        ImGui::TreePop();
    }
}

void Mp4FileSession::ShowBoxesTreeView()
{
    mSomeTreeNodeOpened = false;
    if (!ImGui::BeginTabItem("Boxes"))
        return;

    ImGui::BeginChild("Boxes Tree");

    if (mVirtFileBox)
    {
        ShowTreeNode(mVirtFileBox.get());
    }

    if (mFocusOn != FOCUS_ON_BOXES)
    {
        Z_INFO("focus on boxes\n");
        mFocusChanged = true;
        mFocusOn      = FOCUS_ON_BOXES;
    }
    ImGui::EndChild();

    ImGui::EndTabItem();
}

void Mp4FileSession::ShowTracksTreeView()
{
    if (!ImGui::BeginTabItem("Tracks"))
        return;

    ImGui::BeginChild("Tracks Tree");

    if (parseData().dataAvailable)
    {
        int tree_node_id = 0;

        int node_flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth
                       | ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

        for (size_t idx = 0; idx < parseData().tracksInfo.size(); idx++)
        {
            if (mCurrTrackSelect == (int)idx)
                node_flags |= ImGuiTreeNodeFlags_Selected;
            else
                node_flags &= (~ImGuiTreeNodeFlags_Selected);

            ImGui::TreeNodeEx((void *)(intptr_t)tree_node_id, node_flags, "%s",
                              mp4GetTrackTypeName(parseData().tracksInfo[idx].trackType).c_str());
            tree_node_id++;
            if (isItemClicked())
            {
                if (mCurrTrackSelect != (int)idx)
                {
                    mFocusChanged    = true;
                    mCurrTrackSelect = (int)idx;
                }
            }
        }
    }

    if (mFocusOn != FOCUS_ON_TRACKS)
    {
        mFocusChanged = true;
        mFocusOn      = FOCUS_ON_TRACKS;
        Z_INFO("focus on tracks\n");
    }

    ImGui::EndChild();

    ImGui::EndTabItem();
}

void Mp4FileSession::set_all_open_state(BoxInfo *pBox, bool isClose)
{
    pBox->open_state = isClose ? BoxInfo::FORCE_CLOSE : BoxInfo::FORCE_OPEN;
    if (pBox->sub_list.size() > 0)
    {
        for (auto &sub_box : pBox->sub_list)
        {
            set_all_open_state(sub_box.get(), isClose);
        }
    }
}

void Mp4FileSession::ShowInfoItem(uint64_t boxIdx, const std::string &key, const Mp4BoxData &value)
{
    if (value.getDataType() == MP4_BOX_DATA_TYPE_KEY_VALUE_PAIRS)
    {
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (ImGui::TreeNode(key.c_str()))
        {
            for (size_t item_idx = 0; item_idx < value.size(); item_idx++)
            {
                string subKey = value.kvGetKey(item_idx);
                ShowInfoItem(boxIdx, subKey, *value.kvGetValue(subKey));
            }
            ImGui::TreePop();
        }
    }
    else if (value.getDataType() == MP4_BOX_DATA_TYPE_ARRAY)
    {
        string show_str = key + ": {";
        for (size_t arr_item_idx = 0; arr_item_idx < value.size(); arr_item_idx++)
        {
            show_str += value[arr_item_idx]->toString();
            if (arr_item_idx < value.size() - 1)
                show_str += ", ";
        }
        show_str += "}";

        ImGui::Text("%s", show_str.c_str());
    }
    else if (value.getDataType() == MP4_BOX_DATA_TYPE_TABLE)
    {
        auto table = mBoxInfoTables.find(&value);
        if (table == mBoxInfoTables.end())
            return;

        TextCentral(key);

        table->second.show();
    }
    else if (value.getDataType() == MP4_BOX_DATA_TYPE_BINARY)
    {
        ImGui::Text("%s: ", key.c_str());
        auto binaryViewer = mAllBoxes[boxIdx]->binaryValueViewers.find(key);
        if (binaryViewer != mAllBoxes[boxIdx]->binaryValueViewers.end())
            binaryViewer->second->show();
    }
    else
    {
        if (getAppConfigure().needShowInHex && (key.find("Offset") != string::npos || key.find("Size") != string::npos))
            ImGui::Text("%s: %s", key.c_str(), value.toHexString().c_str());
        else
            ImGui::Text("%s: %s", key.c_str(), value.toString().c_str());
    }
}

int readDataFromFile(const string &filePath, uint8_t *buffer, size_t offset, size_t size)
{
    FILE *fp = fopen(filePath.c_str(), "rb");
    if (!fp)
    {
        IMPORTANT_ERR("Open %s error: %s\n", filePath.c_str(), getSystemError().c_str());
        return -1;
    }

    fseek64(fp, offset, SEEK_SET);
    size_t readSize = fread(buffer, 1, size, fp);
    fclose(fp);

    if (readSize != size)
    {
        ADD_APPLICATION_LOG("Read %s error: %s\n", filePath.c_str(), getSystemError().c_str());
    }

    return 0;
}
int Mp4FileSession::updateData(int type, size_t trackIdx, size_t itemIdx)
{
    switch (type)
    {
        case 0: // sample
        {
            if (trackIdx >= parseData().tracksInfo.size())
                return -1;

            auto &trackInfo = parseData().tracksInfo[trackIdx];
            auto &samples   = trackInfo.mediaInfo->samplesInfo;
            if (itemIdx >= samples.size())
                return -1;

            auto parser = parseData().getParser();

            unique_ptr<Mp4RawSample> pSample;

            int ret;

            if (TRACK_TYPE_VIDEO == trackInfo.trackType && getAppConfigure().showWrappedData)
            {
                auto pVideoFrame = std::make_unique<Mp4VideoFrame>();
                ret              = parser->getVideoSample((uint32_t)trackIdx, (uint32_t)itemIdx, *pVideoFrame);
                pSample          = std::move(pVideoFrame);
            }
            else if (TRACK_TYPE_AUDIO == trackInfo.trackType && getAppConfigure().showWrappedData)
            {
                auto pAudioFrame = std::make_unique<Mp4AudioFrame>();
                ret              = parser->getAudioSample((uint32_t)trackIdx, (uint32_t)itemIdx, *pAudioFrame);
                pSample          = std::move(pAudioFrame);
            }
            else
            {
                pSample = std::make_unique<Mp4RawSample>();
                ret     = parser->getSample((uint32_t)trackIdx, (uint32_t)itemIdx, *pSample);
            }

            if (ret < 0)
            {
                string err = Log::format("Get Track {} Sample {} error: {}", trackIdx, itemIdx, parser->getErrorMessage());
                IMPORTANT_ERR("%s\n", err.c_str());
                setStatus(err, ERR_COLOR);
                return -1;
            }

            if (mBinaryData.bufferSize < pSample->dataSize)
            {
                mBinaryData.bufferSize = pSample->dataSize;
                mBinaryData.buffer     = std::make_unique<uint8_t[]>(mBinaryData.bufferSize);
            }

            memcpy(mBinaryData.buffer.get(), pSample->sampleData.get(), pSample->dataSize);
            mBinaryData.type     = 0;
            mBinaryData.trackIdx = trackIdx;
            mBinaryData.itemIdx  = itemIdx;
            break;
        }
        case 1: // chunk
        {
            if (trackIdx >= parseData().tracksInfo.size())
                return -1;
            auto &trackInfo = parseData().tracksInfo[trackIdx];

            auto &chunks = trackInfo.mediaInfo->chunksInfo;
            if (itemIdx >= chunks.size())
                return -1;

            auto   parser    = parseData().getParser();
            size_t totalSize = 0;

            vector<std::unique_ptr<Mp4RawSample>> samples;
            for (size_t sampleIdx = chunks[itemIdx].sampleStartIdx;
                 sampleIdx < chunks[itemIdx].sampleStartIdx + chunks[itemIdx].sampleCount; sampleIdx++)
            {
                if (sampleIdx >= parseData().tracksInfo[trackIdx].mediaInfo->samplesInfo.size())
                    break;
                unique_ptr<Mp4RawSample> sample;

                int ret = 0;

                if (TRACK_TYPE_VIDEO == trackInfo.trackType && getAppConfigure().showWrappedData)
                {
                    auto pVideoFrame = std::make_unique<Mp4VideoFrame>();
                    ret              = parser->getVideoSample((uint32_t)trackIdx, (uint32_t)sampleIdx, *pVideoFrame);
                    sample           = std::move(pVideoFrame);
                }
                else if (TRACK_TYPE_AUDIO == trackInfo.trackType && getAppConfigure().showWrappedData)
                {
                    auto pAudioFrame = std::make_unique<Mp4AudioFrame>();
                    ret              = parser->getAudioSample((uint32_t)trackIdx, (uint32_t)sampleIdx, *pAudioFrame);
                    sample           = std::move(pAudioFrame);
                }
                else
                {
                    auto pSample = std::make_unique<Mp4RawSample>();
                    ret          = parser->getSample((uint32_t)trackIdx, (uint32_t)sampleIdx, *pSample);
                    sample       = std::move(pSample);
                }

                if (ret < 0)
                {
                    string err = Log::format("Get Track {} Sample {} error: {}", trackIdx, sampleIdx, parser->getErrorMessage());
                    IMPORTANT_ERR("%s\n", err.c_str());
                    setStatus(err, ERR_COLOR);
                    return -1;
                }
                totalSize += sample->dataSize;
                samples.push_back(std::move(sample));
            }
            if (mBinaryData.bufferSize < totalSize)
            {
                mBinaryData.bufferSize = totalSize;
                mBinaryData.buffer     = std::make_unique<uint8_t[]>(mBinaryData.bufferSize);
            }

            size_t offset = 0;
            for (auto &pSample : samples)
            {
                memcpy(mBinaryData.buffer.get() + offset, pSample->sampleData.get(), pSample->dataSize);
                offset += pSample->dataSize;
            }
            mBinaryData.type     = 1;
            mBinaryData.trackIdx = trackIdx;
            mBinaryData.itemIdx  = itemIdx;
            break;
        }
        default:
            return -1;
    }

    return 0;
}

bool sampleTableClickable(const std::vector<Mp4SampleItem> &samples, size_t rowIdx, size_t colIdx)
{
    if (rowIdx >= samples.size())
        return false;

    if (colIdx == 0)
        return true;

    return false;
}
void Mp4FileSession::saveCurrentData(const std::string &fileName, size_t size)
{
    FILE *fp = fopen(utf8ToLocal(fileName).c_str(), "wb");
    if (!fp)
    {
        string err = Log::format("Open {} error: {}", fileName, getSystemError());
        IMPORTANT_ERR("%s\n", err.c_str());
        setStatus(err, ERR_COLOR);
        return;
    }

    fwrite(mBinaryData.buffer.get(), 1, size, fp);
    fclose(fp);
    string ok = Log::format("Save To {} Success", fileName);
    IMPORTANT_LOG("%s\n", ok.c_str());
    setStatus(ok);
}

void Mp4FileSession::sampleTableClicked(size_t trackIdx, size_t rowIdx, size_t colIdx)
{
    UNUSED(colIdx);

    if (trackIdx >= parseData().tracksInfo.size())
        return;

    auto &samples = parseData().tracksInfo[trackIdx].mediaInfo->samplesInfo;
    if (rowIdx >= samples.size())
        return;

    Z_INFO("show Sample {}, offset {}, size {}\n", rowIdx, samples[rowIdx].sampleOffset, samples[rowIdx].sampleSize);
    if (updateData(0, trackIdx, rowIdx) < 0)
        return;

    mDataViewer.setUserData(&samples[rowIdx]);
    mDataViewer.setDataCallbacks(
        [](void *userData) -> ImS64
        {
            if (!userData)
                return 0;
            auto pSample = static_cast<Mp4SampleItem *>(userData);
            return pSample->sampleSize;
        },
        [this](ImS64 offset, void *userData) -> uint8_t
        {
            if (!userData)
                return 0;
            auto pSample = static_cast<Mp4SampleItem *>(userData);
            if (offset < 0 || offset >= (int64_t)pSample->sampleSize)
                return 0;
            return mBinaryData.buffer[offset];
        },
        [this](const string &fileName, void *userData)
        {
            if (!userData)
                return;
            auto pSample = static_cast<Mp4SampleItem *>(userData);
            saveCurrentData(fileName, pSample->sampleSize);
        });
    mDataViewer.open();
}

bool chunkTableClickable(const std::vector<Mp4ChunkItem> &chunks, size_t rowIdx, size_t colIdx)
{
    if (rowIdx >= chunks.size())
        return false;

    if (colIdx == 0)
        return true;

    return false;
}

void Mp4FileSession::chunkTableClicked(size_t trackIdx, size_t rowIdx, size_t colIdx)
{
    UNUSED(colIdx);
    if (trackIdx >= parseData().tracksInfo.size())
        return;

    auto &chunks = parseData().tracksInfo[trackIdx].mediaInfo->chunksInfo;
    if (rowIdx >= chunks.size())
        return;

    Z_INFO("show Chunk {}, offset {}, size {}\n", rowIdx, chunks[rowIdx].chunkOffset, chunks[rowIdx].chunkSize);
    mDataViewer.setUserData(&chunks[rowIdx]);
    if (updateData(1, trackIdx, rowIdx) < 0)
        return;

    mDataViewer.setDataCallbacks(
        [](void *userData) -> ImS64
        {
            auto pChunk = static_cast<Mp4ChunkItem *>(userData);
            return pChunk->chunkSize;
        },
        [this](ImS64 offset, void *userData) -> uint8_t
        {
            auto pChunk = static_cast<Mp4ChunkItem *>(userData);
            if (offset < 0 || offset >= (int64_t)pChunk->chunkSize)
                return 0;
            return mBinaryData.buffer[offset];
        },
        [this](const string &fileName, void *userData)
        {
            auto pChunk = static_cast<Mp4ChunkItem *>(userData);
            saveCurrentData(fileName, pChunk->chunkSize);
        });
    mDataViewer.open();
}

void Mp4FileSession::updateSamplesTable()
{
    mSampleDataTables.resize(parseData().tracksInfo.size());

    for (size_t i = 0; i < mSampleDataTables.size(); i++)
    {
        auto &sampleTable = mSampleDataTables[i];
        sampleTable.ScrollFreezeRows(1);
        sampleTable.setTableFlag(TABLE_FLAGS);
        sampleTable.clearColumns();
        sampleTable.addColumn("Idx").addColumn("Offset").addColumn("Size").addColumn("PTS(ms)");

        switch (parseData().tracksInfo[i].trackType)
        {
            case TRACK_TYPE_VIDEO:
            {
                bool showFrameType = false;
                auto codecType     = mp4GetCodecType(parseData().tracksInfo[i].mediaInfo->codecCode);
                if (MP4_CODEC_H264 == codecType || MP4_CODEC_H265 == codecType)
                    showFrameType = true;

                sampleTable.addColumn("DTS(ms)").addColumn("DTS Delta(ms)");
                sampleTable.addColumn("Sample Description Index");
                if (showFrameType)
                    sampleTable.addColumn("Frame Type");
                sampleTable.addColumn("KeyFrame");

                sampleTable.setDataCallbacks(
                    [this, i]() { return parseData().tracksInfo[i].mediaInfo->samplesInfo.size(); },
                    [this, i, showFrameType](size_t rowIdx, size_t colIdx) -> string
                    {
                        if (rowIdx >= parseData().tracksInfo[i].mediaInfo->samplesInfo.size())
                            return "";
                        auto &curItem = parseData().tracksInfo[i].mediaInfo->samplesInfo[rowIdx];
                        switch (colIdx)
                        {
                            default:
                                break;
                            case 0:
                                return to_string(curItem.sampleIdx + 1);
                            case 1:
                                if (getAppConfigure().needShowInHex)
                                    return Log::format("{#x}", curItem.sampleOffset);
                                else
                                    return to_string(curItem.sampleOffset);
                            case 2:
                                if (getAppConfigure().needShowInHex)
                                    return Log::format("{#x}", curItem.sampleSize);
                                else
                                    return to_string(curItem.sampleSize);
                            case 3:
                                return to_string(curItem.ptsMs);
                            case 4:
                                return to_string(curItem.dtsMs);
                            case 5:
                                return to_string(curItem.dtsDeltaMs);
                            case 6:
                                return to_string(curItem.sampleDescriptionIndex);
                        }
                        if (showFrameType)
                        {
                            if (colIdx == 7)
                            {
                                if (getAppConfigure().showRawFrameType)
                                {
                                    string str;
                                    for (size_t idx = 0; idx < curItem.naluTypes.size(); idx++)
                                    {
                                        str += to_string(curItem.naluTypes[idx]);
                                        if (idx < curItem.naluTypes.size() - 1)
                                        {
                                            str += ", ";
                                        }
                                    }
                                    return str;
                                }
                                else
                                {
                                    return mp4GetFrameTypeStr(curItem.frameType);
                                }
                            }
                            else if (colIdx == 8)
                                return curItem.isKeyFrame ? "True" : "False";
                        }
                        else
                        {
                            if (colIdx == 7)
                                return curItem.isKeyFrame ? "True" : "False";
                        }
                        return "";
                    },
                    std::bind(sampleTableClickable, std::ref(parseData().tracksInfo[i].mediaInfo->samplesInfo),
                              std::placeholders::_1, std::placeholders::_2),
                    std::bind(&Mp4FileSession::sampleTableClicked, this, i, std::placeholders::_1, std::placeholders::_2));
                break;
            }
            case TRACK_TYPE_AUDIO:
            {
                sampleTable.addColumn("PTS Delta(ms)");
                sampleTable.setDataCallbacks(
                    [this, i]() { return parseData().tracksInfo[i].mediaInfo->samplesInfo.size(); },
                    [this, i](size_t rowIdx, size_t colIdx) -> string
                    {
                        if (rowIdx >= parseData().tracksInfo[i].mediaInfo->samplesInfo.size())
                            return "";
                        auto &cur_item = parseData().tracksInfo[i].mediaInfo->samplesInfo[rowIdx];
                        switch (colIdx)
                        {
                            case 0:
                                return to_string(cur_item.sampleIdx);
                            case 1:
                                if (getAppConfigure().needShowInHex)
                                    return Log::format("{#x}", cur_item.sampleOffset);
                                else
                                    return to_string(cur_item.sampleOffset);
                            case 2:
                                if (getAppConfigure().needShowInHex)
                                    return Log::format("{#x}", cur_item.sampleSize);
                                else
                                    return to_string(cur_item.sampleSize);
                            case 3:
                                return to_string(cur_item.ptsMs);
                            case 4:
                                return to_string(cur_item.dtsDeltaMs);
                            default:
                                return "";
                        }
                    },
                    std::bind(sampleTableClickable, ref(parseData().tracksInfo[i].mediaInfo->samplesInfo), std::placeholders::_1,
                              std::placeholders::_2),
                    std::bind(&Mp4FileSession::sampleTableClicked, this, i, std::placeholders::_1, std::placeholders::_2));
                break;
            }
            default:
            {
                sampleTable.setDataCallbacks(
                    [this, i]() { return parseData().tracksInfo[i].mediaInfo->samplesInfo.size(); },
                    [this, i](size_t rowIdx, size_t colIdx) -> string
                    {
                        if (rowIdx >= parseData().tracksInfo[i].mediaInfo->samplesInfo.size())
                            return "";
                        auto &cur_item = parseData().tracksInfo[i].mediaInfo->samplesInfo[rowIdx];
                        switch (colIdx)
                        {
                            case 0:
                                return to_string(cur_item.sampleIdx);
                            case 1:
                                if (getAppConfigure().needShowInHex)
                                    return Log::format("{#x}", cur_item.sampleOffset);
                                else
                                    return to_string(cur_item.sampleOffset);
                            case 2:
                                if (getAppConfigure().needShowInHex)
                                    return Log::format("{#x}", cur_item.sampleSize);
                                else
                                    return to_string(cur_item.sampleSize);
                            case 3:
                                return to_string(cur_item.ptsMs);
                            default:
                                return "";
                        }
                    },
                    std::bind(sampleTableClickable, ref(parseData().tracksInfo[i].mediaInfo->samplesInfo), std::placeholders::_1,
                              std::placeholders::_2),
                    std::bind(&Mp4FileSession::sampleTableClicked, this, i, std::placeholders::_1, std::placeholders::_2));
                break;
            }
        }
    }
}

void Mp4FileSession::updateChunksTable()
{
    if (mCurrTrackSelect >= (int)parseData().tracksInfo.size())
        return;
    mChunkDataTables.resize(parseData().tracksInfo.size());
    for (size_t i = 0; i < mChunkDataTables.size(); i++)
    {
        auto &chunkTable = mChunkDataTables[i];
        chunkTable.ScrollFreezeRows(1);
        chunkTable.setTableFlag(TABLE_FLAGS);
        chunkTable.clearColumns();
        chunkTable.addColumn("Idx");
        chunkTable.addColumn("Offset");
        chunkTable.addColumn("Size");
        chunkTable.addColumn("Sample Start");
        chunkTable.addColumn("Sample Count");
        chunkTable.addColumn("Sample Description Index");
        chunkTable.addColumn("Start PTS(ms)");
        chunkTable.addColumn("Delta(ms)");
        chunkTable.addColumn("Avg Bitrate(Kbps)");
        chunkTable.setDataCallbacks(
            [this, i]() { return parseData().tracksInfo[i].mediaInfo->chunksInfo.size(); },
            [this, i](size_t rowIdx, size_t colIdx) -> string
            {
                if (rowIdx >= parseData().tracksInfo[i].mediaInfo->chunksInfo.size())
                    return "";
                auto &cur_item = parseData().tracksInfo[i].mediaInfo->chunksInfo[rowIdx];
                switch (colIdx)
                {
                    case 0:
                        return to_string(cur_item.chunkIdx + 1);
                    case 1:
                        if (getAppConfigure().needShowInHex)
                            return Log::format("{#x}", cur_item.chunkOffset);
                        else
                            return to_string(cur_item.chunkOffset);
                    case 2:
                        if (getAppConfigure().needShowInHex)
                            return Log::format("{#x}", cur_item.chunkSize);
                        else
                            return to_string(cur_item.chunkSize);
                    case 3:
                        return to_string(cur_item.sampleStartIdx);
                    case 4:
                        return to_string(cur_item.sampleCount);
                    case 5:
                        return to_string(cur_item.sampleDescriptionIndex);
                    case 6:
                        return to_string(cur_item.startPtsMs);
                    case 7:
                        return to_string(cur_item.durationMs);
                    case 8:
                        return to_string(cur_item.avgBitrateBps / 1024.f);
                    default:
                        return "";
                }
            },
            std::bind(chunkTableClickable, ref(parseData().tracksInfo[i].mediaInfo->chunksInfo), std::placeholders::_1,
                      std::placeholders::_2),
            std::bind(&Mp4FileSession::chunkTableClicked, this, i, std::placeholders::_1, std::placeholders::_2));
    }
}

void Mp4FileSession::showMp4InfoTab()
{
    if (mDockId == 0)
    {
        mDockId = ImGui::GetID(("Mp4InfoDockSpace" + mIdSuffix).c_str());
    }

    ImGui::DockSpace(mDockId, {0, 0}, ImGuiDockNodeFlags_AutoHideTabBar);
    splitDock(mDockId, ImGuiDir_Left, 0.3f, &mDockIdLeft, &mDockIdRight);

    ImGui::SetNextWindowDockID(mDockIdLeft);
    ImGui::Begin(("Leading" + mIdSuffix).c_str(), nullptr);
    ImGui::BeginTabBar(("Leadings" + mIdSuffix).c_str(), ImGuiTabBarFlags_FittingPolicyResizeDown);

    if (ImGui::IsKeyPressed(ImGuiKey_F) && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && mFocusOn == FOCUS_ON_BOXES)
        set_all_open_state(mVirtFileBox.get(), mSomeTreeNodeOpened);

    ShowBoxesTreeView();
    ShowTracksTreeView();
    ImGui::EndTabBar();
    ImGui::End();

    ImGui::SetNextWindowDockID(mDockIdRight);
    mInfoWindow.show();

    if (!mInitialFocusDone)
    {
        Z_INFO("set focus\n");
        ImGui::SetWindowFocus("Boxes");
        mInitialFocusDone = true;
    }
}

void Mp4FileSession::reset()
{
    mVideoStreamInfo.cancelDecode();
    parseData().clear();

    mCurrBoxSelect      = nullptr;
    mCurrTrackSelect    = -1;
    mBoxCount           = 0;
    mSomeTreeNodeOpened = false;
    mVirtFileBox.reset();
    mAllBoxes.clear();
    mBoxInfoTables.clear();
    mSampleDataTables.clear();
    mChunkDataTables.clear();
    mVideoStreamInfo.resetData();

    mBinaryData.buffer.reset();
    mBinaryData.dataSize   = 0;
    mBinaryData.bufferSize = 0;

    mBoxBinaryViewer.setUserData(nullptr);
    mDataViewer.setUserData(nullptr);
    mDataViewer.close();

    setStatus("");
    setParseProgress(false);
}

void Mp4FileSession::WrapDatacheckBox()
{
    if (ImGui::Checkbox("Show Wrapped Data", &getAppConfigure().showWrappedData))
    {
        updateData(mBinaryData.type, mBinaryData.trackIdx, mBinaryData.itemIdx);
    }
    ImGui::SetItemTooltip("If this is checked:\n"
                          "SPS/PPS/VPS... and start code will be added to video data(H264/H265);\n"
                          "Adts header will be added to audio data(AAC).\n");

    ImGui::Checkbox("Show Raw Frame Type", &getAppConfigure().showRawFrameType);
}
void Mp4FileSession::ShowInfoView()
{
    if (mFocusChanged)
    {
        Z_INFO("Focus on {}, select {}:{}\n", mFocusOn, mCurrBoxSelect ? mCurrBoxSelect->box_type : "null", mCurrTrackSelect);
        mFocusChanged = false;
    }

    if (FOCUS_ON_BOXES == mFocusOn)
    {
        if (mCurrBoxSelect)
        {
            if (getAppConfigure().showBoxBinaryData)
            {
                mBoxBinaryViewer.show();
                string err = mBoxBinaryViewer.getError();
                if (!err.empty())
                {
                    setStatus(err, ERR_COLOR);
                }
                while (!err.empty())
                {
                    ADD_APPLICATION_LOG("%s\n", err.c_str());
                    err = mBoxBinaryViewer.getError();
                }
            }
            else
            {
                for (size_t item_idx = 0; item_idx < mCurrBoxSelect->pdata->size(); item_idx++)
                {
                    string key   = mCurrBoxSelect->pdata->kvGetKey(item_idx);
                    auto   value = mCurrBoxSelect->pdata->kvGetValue(key);
                    ShowInfoItem(mCurrBoxSelect->box_index, key, *value);
                }
            }
        }
    }
    else if (FOCUS_ON_TRACKS == mFocusOn)
    {
        if (mCurrTrackSelect >= 0)
        {
            if (mCurrTrackSelect < (int)parseData().tracksInfo.size())
            {
                ImGui::BeginTabBar(("Informations" + mIdSuffix).c_str(), ImGuiTabBarFlags_FittingPolicyResizeDown);

                if (ImGui::BeginTabItem("Sample Info"))
                {
                    WrapDatacheckBox();
                    mSampleDataTables[mCurrTrackSelect].show();
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Chunk Info"))
                {
                    WrapDatacheckBox();
                    mChunkDataTables[mCurrTrackSelect].show();

                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
    }
}

void Mp4FileSession::updateBoxDataTables(uint64_t boxIdx, const string &key, const Mp4BoxData &value)
{
    if (MP4_BOX_DATA_TYPE_KEY_VALUE_PAIRS == value.getDataType())
    {
        for (size_t item_idx = 0; item_idx < value.size(); item_idx++)
        {
            string subKey   = value.kvGetKey(item_idx);
            auto   subValue = value.kvGetValue(subKey);
            if (subValue == nullptr)
                continue;
            updateBoxDataTables(boxIdx, subKey, *subValue);
        }
    }
    else if (MP4_BOX_DATA_TYPE_TABLE == value.getDataType())
    {
        ImGuiItemTable table(key + "Table##" + std::to_string(boxIdx));
        table.setTableFlag(TABLE_FLAGS);
        for (size_t header_idx = 0; header_idx < value.tableGetColumnCount(); header_idx++)
        {
            table.addColumn(value.tableGetColumnName(header_idx));
        }
        table.setDataCallbacks([&]() { return value.size(); },
                               [&](size_t rowIdx, size_t colIdx) -> string
                               {
                                   if (rowIdx >= value.size())
                                       return "";
                                   auto cur_item = value.tableGetRow(rowIdx);
                                   if (getAppConfigure().needShowInHex
                                       && (value.tableGetColumnName(colIdx).find("Offset") != string::npos
                                           || value.tableGetColumnName(colIdx).find("Size") != string::npos))
                                       return cur_item->arrayGetData(colIdx)->toHexString();
                                   else
                                       return cur_item->arrayGetData(colIdx)->toString();
                               });

        mBoxInfoTables[&value] = table;
    }
}
void Mp4FileSession::updateBoxDataTables(const BoxInfo &box)
{
    for (uint64_t item_idx = 0; item_idx < box.pdata->size(); item_idx++)
    {
        string key   = box.pdata->kvGetKey(item_idx);
        auto   value = box.pdata->kvGetValue(key);
        if (value == nullptr)
            continue;
        updateBoxDataTables(box.box_index, key, *value);
    }
    for (auto &sub_box : box.sub_list)
    {
        updateBoxDataTables(*sub_box.get());
    }
}

void createBinaryViewer(BoxInfo *pBoxInfo, const string &key, const Mp4BoxData *pData)
{
    if (pData->getDataType() == MP4_BOX_DATA_TYPE_BINARY)
    {
        auto title = std::to_string(pBoxInfo->box_index) + " " + pBoxInfo->box_type + key;
        if (pBoxInfo->binaryValueViewers.find(key) != pBoxInfo->binaryValueViewers.end())
        {
            ADD_APPLICATION_LOG("duplicate key: %s for box %s(%d_\n", key.c_str(), pBoxInfo->box_type.c_str(),
                                pBoxInfo->box_index);
            return;
        }

        auto newViewer = std::make_shared<ImGuiBinaryViewer>(title, true);
        newViewer->setSize(ImVec2(0, 150));
        newViewer->setUserData((void *)pData);
        newViewer->setDataCallbacks(
            [](const void *userData)
            {
                auto pData = (Mp4BoxData *)userData;
                return pData->size();
            },
            [](uint64_t offset, const void *userData) -> uint8_t
            {
                auto pData = (Mp4BoxData *)userData;
                if (offset >= pData->size())
                    return 0;
                return pData->binaryGetData(offset);
            },
            [](const std::string &filePath, const void *userData)
            {
                auto     pData = (Mp4BoxData *)userData;
                uint64_t size  = pData->binaryGetSize();

                FILE *fp = fopen(filePath.c_str(), "wb+");
                if (fp == nullptr)
                {
                    IMPORTANT_ERR("Open %s Fail: %s", localToUtf8(filePath).c_str(), getLastError().c_str());
                    return;
                }
                for (uint64_t i = 0; i < size; i++)
                {
                    uint8_t data = pData->binaryGetData(i);
                    fwrite(&data, sizeof(uint8_t), 1, fp);
                }
                fclose(fp);
                IMPORTANT_LOG("Save To %s Success\n", localToUtf8(filePath).c_str());
            });
        pBoxInfo->binaryValueViewers.insert(std::make_pair(key, newViewer));
    }
    else if (pData->getDataType() == MP4_BOX_DATA_TYPE_KEY_VALUE_PAIRS)
    {
        for (size_t item_idx = 0; item_idx < pData->size(); item_idx++)
        {
            string subKey   = pData->kvGetKey(item_idx);
            auto   subValue = pData->kvGetValue(subKey);
            createBinaryViewer(pBoxInfo, subKey, subValue.get());
        }
    }
    else if (pData->getDataType() == MP4_BOX_DATA_TYPE_ARRAY)
    {
        for (size_t item_idx = 0; item_idx < pData->size(); item_idx++)
        {
            auto subValue = pData->arrayGetData(item_idx);
            createBinaryViewer(pBoxInfo, combineString(key, "[", item_idx, "]"), subValue.get());
        }
    }
}

shared_ptr<BoxInfo> Mp4FileSession::getBoxInfo(const Mp4Box *pBox, int layer, int &boxCount)
{
    shared_ptr<BoxInfo> boxInfo = std::make_shared<BoxInfo>();

    boxInfo->layer     = layer;
    boxInfo->box_index = boxCount++;
    boxInfo->box_type  = pBox->getBoxTypeStr();
    boxInfo->pdata     = pBox->getData();

    boxInfo->boxPosition    = pBox->getBoxPos();
    boxInfo->boxSize        = pBox->getBoxSize();
    boxInfo->sourceFilePath = parseData().getParser()->getFilePath();

    createBinaryViewer(boxInfo.get(), "", boxInfo->pdata.get());

    mAllBoxes.push_back(boxInfo.get());
    auto boxes = pBox->getSubBoxes();
    for (auto &sub_box : boxes)
    {
        auto subBoxInfo = getBoxInfo(sub_box.get(), layer + 1, boxCount);
        boxInfo->sub_list.push_back(subBoxInfo);
    }
    return boxInfo;
}

void Mp4FileSession::resetFileInfo()
{
    mCurrBoxSelect   = nullptr;
    mCurrTrackSelect = -1;

    mVideoStreamInfo.cancelDecode();
    parseData().updateData();

    // update box table data
    int  boxCount          = 0;
    auto top               = parseData().getParser()->asBox();
    mVirtFileBox           = getBoxInfo(top.get(), 0, boxCount);
    mVirtFileBox->box_type = localToUtf8(mVirtFileBox->box_type);

    mBoxInfoTables.clear();
    updateBoxDataTables(*mVirtFileBox);

    mCurrBoxSelect = mVirtFileBox.get();
    mBoxBinaryViewer.setUserData(mVirtFileBox.get());
    mCurrTrackSelect = 0;

    // update imgui items
    updateSamplesTable();
    updateChunksTable();

    if (!parseData().videoTracksIdx.empty())
    {
        mVideoStreamInfo.resetData();
    }
}

void Mp4FileSession::startParse(const std::string &file_path)
{
    if (parseData().isRunning())
    {
        parseData().stop();
    }

    reset();

    parseData().toParseFilePath = file_path;
    if (parseData().startParse(OPERATION_PARSE_FILE) < 0)
    {
        string fail = combineString("Parse ", getProperFilePathForStatus(file_path), " Fail");
        IMPORTANT_ERR("%s", fail.c_str());
        setStatus(fail, ERR_COLOR);
        setParseProgress(false);
        return;
    }
    setStatus(combineString("Parsing ", getProperFilePathForStatus(file_path), "..."));
    setParseProgress(true, 0.f);
}

uint64_t Mp4FileSession::sNextSessionId = 1;

Mp4FileSession::Mp4FileSession() : mInfoWindow("Information")
{
    mSessionId = sNextSessionId++;
    mIdSuffix  = "##" + std::to_string(mSessionId);

    mInfoWindow.setTitle("Information" + mIdSuffix);
    mBoxBinaryViewer.setTitle("Box Data##Binary" + mIdSuffix);
    mDataViewer.setTitle("Binary Data##Data" + mIdSuffix);

    mVideoStreamInfo.setParseData(mParseData);
    mVideoStreamInfo.setUiIdSuffix(mIdSuffix);
    mVideoStreamInfo.setStatusCallback([this](const std::string &status, ImU32 color) { setStatus(status, color); });
    mVideoStreamInfo.setImageSampleType(getAppConfigure().imageSampleType);

    mParseData->onFrameParsed = [this](unsigned int trackIdx, int frameIdx, H26X_FRAME_TYPE_E frameType)
    { mVideoStreamInfo.updateFrameInfo(trackIdx, frameIdx, frameType); };

    mBoxBinaryViewer.setDataCallbacks(getBoxSize, getBoxData, SaveBoxData);

    mInfoWindow.setContent([&]() { ShowInfoView(); });
    mInfoWindow.removeHoveredFlag(ImGuiHoveredFlags_ChildWindows);
    mInfoWindow.open();
}

Mp4FileSession::~Mp4FileSession()
{
    mVideoStreamInfo.cancelDecode();
    mParseData->clear();
    mVideoStreamInfo.resetData();
}

bool Mp4FileSession::isEmpty() const
{
    return mParseData->curFilePath.empty() && mParseData->toParseFilePath.empty() && !mParseData->isRunning()
        && !mParseData->dataAvailable;
}

std::string Mp4FileSession::displayName() const
{
    if (!mParseData->curFilePath.empty())
        return getProperFilePathForStatus(mParseData->curFilePath);
    if (!mParseData->toParseFilePath.empty())
        return getProperFilePathForStatus(mParseData->toParseFilePath);
    return "Untitled";
}

std::string Mp4FileSession::tabLabel() const
{
    return displayName() + mIdSuffix;
}

void Mp4FileSession::setStatus(const std::string &status, ImU32 color)
{
    mStatusString = status;
    while (!mStatusString.empty() && (mStatusString.back() == '\n' || mStatusString.back() == '\r'))
        mStatusString.pop_back();
    mStatusColor = color;
}

void Mp4FileSession::setParseProgress(bool on, float fraction)
{
    mShowParseProgress = on;
    mParseProgress     = on ? ROUND(0, fraction, 1) : 0.f;
}

void Mp4FileSession::applyAppStatusBar(ImGui::IImGuiWindow &appWindow) const
{
    appWindow.setStatus(mStatusString, mStatusColor);
    appWindow.setStatusProgressBar(mShowParseProgress, mParseProgress);
}

void Mp4FileSession::tick()
{
    if (parseData().isRunning())
    {
        if (OPERATION_PARSE_FILE == parseData().getCurrentOperation())
        {
            setStatus(combineString("Parsing ", getProperFilePathForStatus(parseData().toParseFilePath), "..."));
            setParseProgress(true, parseData().getParseFileProgress());
        }
        else if (OPERATION_PARSE_FRAME_TYPE == parseData().getCurrentOperation())
        {
            setStatus(combineString("Parse ", getProperFilePathForStatus(parseData().curFilePath),
                                    " Done, Extracting type of every frame..."));
            setParseProgress(true, parseData().getParseFrameTypeProgress());
        }

        Z_INFO("Wait for parsing\n");
    }
    if (MyThread::STATE_FINISHED == parseData().getState())
    {
        parseData().stop();
        if (OPERATION_PARSE_FILE == parseData().getCurrentOperation())
        {
            if (parseData().dataAvailable)
            {
                resetFileInfo();
                parseData().startParse(OPERATION_PARSE_FRAME_TYPE);
                setStatus(combineString("Parse ", getProperFilePathForStatus(parseData().curFilePath),
                                        " Done, Extracting type of every frame..."));
                setParseProgress(true, 0.f);
            }
            else
            {
                string err = parseData().getParser()->getErrorMessage();
                if (err.empty())
                    err = combineString("Parse ", getProperFilePathForStatus(parseData().toParseFilePath), " Fail");
                setStatus(err, ERR_COLOR);
                setParseProgress(false);
            }
        }
        else if (OPERATION_PARSE_FRAME_TYPE == parseData().getCurrentOperation())
        {
            if (parseData().dataAvailable)
            {
                setStatus(combineString("Parse ", getProperFilePathForStatus(parseData().curFilePath), " Done"));
            }
            setParseProgress(false);
        }
    }
}

void Mp4FileSession::render()
{
    ImGui::BeginTabBar(("Different Infos" + mIdSuffix).c_str(), ImGuiTabBarFlags_FittingPolicyResizeDown);

    if (ImGui::BeginTabItem(("Mp4Info" + mIdSuffix).c_str()))
    {
        showMp4InfoTab();
        mDataViewer.show();
        ImGui::EndTabItem();
    }

    if (ImGui::BeginTabItem(("Video Stream" + mIdSuffix).c_str()))
    {
        mVideoStreamInfo.show();

        ImGui::EndTabItem();
    }

    ImGui::EndTabBar();
}
