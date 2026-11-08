#include "app/AppDraw.h"
#include "app/AppRecordingHelpers.h"
#include <algorithm>

namespace
{
const std::vector<RecordingsState::RecordingItem::ParticipantUi> *Participants(AppContext *ctx)
{
    const auto selected = ctx->recordings.selectedIndex;
    if (selected < 0 || static_cast<std::size_t>(selected) >= ctx->recordings.recordingItems.size())
        return nullptr;
    return &ctx->recordings.recordingItems[selected].participants;
}
} // namespace

HWND CreateBeanFileList(HWND parent, int controlId, AppContext *ctx, BeanFileListKind kind)
{
    if (!parent || !ctx)
        return nullptr;
    BeanFileListModel model;
    model.owner = ctx->mainWindow;
    model.count = [ctx, kind]() -> std::size_t {
        if (kind == BeanFileListKind::Participants)
        {
            const auto *party = Participants(ctx);
            return party ? party->size() : 0;
        }
        return kind == BeanFileListKind::Recordings ? ctx->recordings.recordingItems.size()
                                                    : ctx->youtube.mediaItems.size();
    };
    model.selection = [ctx, kind]() -> int & {
        if (kind == BeanFileListKind::Participants)
            return ctx->recordings.participantsSelectedIndex;
        return kind == BeanFileListKind::Recordings ? ctx->recordings.selectedIndex : ctx->youtube.mediaSelectedIndex;
    };
    model.row = [ctx, kind](std::size_t index) {
        BeanFileListRow row;
        if (kind == BeanFileListKind::Participants)
        {
            const auto &person = (*Participants(ctx))[index];
            std::wstring name = IsLikelyInvalidParticipantName(person.name) ? L"(unknown)" : person.name;
            row.iconIndex = ResolveParticipantSpecIconIndex(ctx, person.className, person.specName);
            row.icons = ctx->recordings.participantSpecIcons;
            if (row.iconIndex == I_IMAGENONE && !person.specAbbrev.empty())
                name += L" [" + person.specAbbrev + L"]";
            row.cells = {name};
            row.accent = person.classColor;
        }
        else if (kind == BeanFileListKind::Recordings)
        {
            const auto &item = ctx->recordings.recordingItems[index];
            row.cells = {item.dungeonName, item.keystoneText, item.durationText, item.dateText, L""};
            row.accent = item.outcome == RecordingsState::RecordingItem::Outcome::Success   ? kColorSuccess
                         : item.outcome == RecordingsState::RecordingItem::Outcome::Failure ? kColorFailure
                                                                                            : kColorTextPrimary;
        }
        else
        {
            const auto &item = ctx->youtube.mediaItems[index];
            row.cells = {item.type == YouTubeMediaType::Clip
                             ? L"Clip"
                             : (item.triggerReason == "manual" || item.triggerReason.empty() ? L"Manual" : L"M+"),
                         item.path.filename().wstring(), FormatLocalDate(FileTimeToSystemClock(item.modified))};
        }
        return row;
    };
    model.action = [ctx](HWND source, BeanFileListAction action, int value) {
        const UINT message = action == BeanFileListAction::Selection ? WM_BEAN_FILE_LIST_SELECTION
                             : action == BeanFileListAction::Sort    ? WM_BEAN_FILE_LIST_COLUMN_CLICK
                             : action == BeanFileListAction::Open    ? WM_BEAN_FILE_LIST_DOUBLE_CLICK
                                                                     : WM_BEAN_FILE_LIST_ACTION;
        // Selection is applied before an ensuing double click or clip action.
        SendMessageW(ctx->mainWindow, message, reinterpret_cast<WPARAM>(source), value);
    };
    return CreateBeanFileListControl(parent, controlId, kind, std::move(model));
}
