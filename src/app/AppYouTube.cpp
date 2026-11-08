#include "app/AppYouTube.h"

#include "app/AppDraw.h"
#include "app/AppRecordingHelpers.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

int GetSelectedYouTubeMediaIndex(AppContext* ctx)
{
    if (!ctx || !ctx->youtube.mediaList) {
        return -1;
    }
    return GetBeanFileListSelectedIndex(ctx->youtube.mediaList);
}

std::wstring DefaultYouTubeTitle(const std::filesystem::path& path)
{
    auto title = path.stem().wstring();
    if (title.empty()) {
        title = path.filename().wstring();
    }
    std::replace(title.begin(), title.end(), L'_', L' ');
    return title;
}

void SortYouTubeMediaItems(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    YouTubeMediaSortColumn sortColumn = YouTubeMediaSortColumn::Type;
    switch (ctx->youtube.sortColumn) {
    case YouTubeState::YouTubeSortColumn::Name:
        sortColumn = YouTubeMediaSortColumn::Name;
        break;
    case YouTubeState::YouTubeSortColumn::Date:
        sortColumn = YouTubeMediaSortColumn::Date;
        break;
    case YouTubeState::YouTubeSortColumn::Type:
        break;
    }
    SortYouTubeMediaFiles(
        ctx->youtube.mediaItems,
        sortColumn,
        ctx->youtube.sortAscending);
}

bool YouTubeMediaItemsEqual(
    const std::vector<YouTubeMediaFile>& left,
    const std::vector<YouTubeMediaFile>& right)
{
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t index = 0; index < left.size(); ++index) {
        if (left[index].path.lexically_normal() != right[index].path.lexically_normal()
            || left[index].type != right[index].type
            || left[index].triggerReason != right[index].triggerReason
            || left[index].modified != right[index].modified
            || left[index].size != right[index].size) {
            return false;
        }
    }
    return true;
}

void RepopulateYouTubeMediaList(AppContext* ctx)
{
    if (!ctx || !ctx->youtube.mediaList) {
        return;
    }

    ctx->youtube.mediaSelectedIndex = -1;
    RefreshBeanFileList(ctx->youtube.mediaList);
}


