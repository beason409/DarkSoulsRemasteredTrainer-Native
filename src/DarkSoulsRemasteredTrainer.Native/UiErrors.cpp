#include "UiErrors.hpp"

#include <windows.h>

#include <algorithm>
#include <string_view>
#include <utility>

namespace dsr {
namespace {

struct ErrorTranslation {
    std::wstring_view chinese;
    const wchar_t* english;
};

// Errors stay in the game and catalog code's existing language until the UI displays them.
constexpr ErrorTranslation translations[] = {
    {L"无法创建修改器界面控件。", L"Could not create the trainer controls."},
    {L"找不到修改器图标。", L"Could not load the trainer icon."},
    {L"无法初始化输入框。", L"Could not initialize the input field."},
    {L"无法初始化 Windows 界面控件。", L"Could not initialize the Windows controls."},
    {L"无法注册修改器页面。", L"Could not register the trainer pages."},
    {L"无法注册修改器窗口。", L"Could not register the trainer window."},
    {L"无法读取窗口所在的显示器。", L"Could not identify the monitor for the trainer window."},
    {L"无法访问游戏进程，请检查权限后重试。", L"Could not access the game process. Check permissions and try again."},
    {L"暂时无法枚举游戏进程，请重试。", L"Could not list running game processes. Try again."},
    {L"检测到多个游戏实例，请保留一个实例后重试。", L"Multiple game instances are running. Close the extra instances and try again."},
    {L"无法确认游戏进程，请重试。", L"Could not verify the game process. Try again."},
    {L"游戏已退出。", L"The game has exited."},
    {L"无法写入游戏的角色数值。", L"Could not update the character's stats."},
    {L"写入结果不完整，请重新读取角色数值。", L"The update was incomplete. Refresh the character's stats."},
    {L"未找到游戏。请先从 Steam 启动《黑暗之魂：重制版》。", L"Game not found. Launch Dark Souls Remastered from Steam."},
    {L"暂时无法读取游戏模块，请重试。", L"Could not read the game's modules. Try again."},
    {L"暂时无法读取游戏路径，请重试。", L"Could not read the game's path. Try again."},
    {L"当前游戏版本未适配。支持 Steam Build 10943698。", L"This game version is unsupported. Use Steam Build 10943698."},
    {L"连接时游戏已退出。", L"The game exited while connecting."},
    {L"请在游戏的网络设置中选择离线启动，重进游戏后再连接。", L"Set Launch Setting to Offline in the game's network settings, restart the game, and reconnect."},
    {L"角色已切换或暂未就绪，请进入游戏后重试。", L"The character changed or is still loading. Load your character and try again."},
    {L"魂数量须为 0 到 999999999 的整数。", L"Enter a whole number of souls from 0 to 999,999,999."},
    {L"游戏中的魂数量已变化，请核对当前值后重试。", L"The soul count changed in the game. Check the current count and try again."},
    {L"已写入，游戏状态随后发生变化。请核对屏幕上的当前值。", L"The value was written, then the game state changed. Check the current value on screen."},
    {L"此功能正在适配当前版本。", L"This feature is still being adapted for the current version."},
    {L"数值超出此功能的支持范围。", L"The value is outside the supported range for this feature."},
    {L"该功能仍在等待恢复，请等恢复完成后再启用。", L"Restoration is still pending for this feature. Wait for it to finish before enabling it again."},
    {L"需要载入原离线角色才能关闭已启用的功能。退出游戏可清除本次会话的运行时修改。", L"Load the original offline character to disable active features. Quitting the game clears temporary changes from this session."},
    {L"部分功能仍在等待恢复，请保持游戏和修改器开启，或退出游戏清除剩余运行时修改。", L"Some changes still need to be restored. Keep the game and trainer open, or quit the game to clear the remaining temporary changes."},
    {L"当前功能暂无法执行。", L"This feature is temporarily unavailable."},
    {L"暂时无法读取当前角色属性。", L"Could not read the current character's attributes."},
    {L"已提交属性修改，请核对当前角色数值。", L"The attribute change was submitted. Check the character's current value."},
    {L"暂时无法读取功能对应的游戏数据。", L"Could not read the game data for this feature."},
    {L"无效的修改功能。", L"Invalid trainer feature."},
    {L"暂时无法同步游戏线程，请稍后再试。", L"Could not synchronize with the game's threads. Try again shortly."},
    {L"暂时无法更新游戏指令。", L"Could not update the game's instructions."},
    {L"暂时无法同步游戏指令。", L"Could not synchronize the game's instructions."},
    {L"暂时无法恢复游戏指令的内存保护。", L"Could not restore the game's instruction memory protection."},
    {L"游戏指令与已验证的版本不符。", L"The game's instructions differ from the verified version."},
    {L"暂时无法确认游戏指令已更新。", L"Could not verify that the game's instructions were updated."},
    {L"游戏的命中判定与已验证的版本不符。", L"The game's hit detection differs from the verified version."},
    {L"无法验证无敌保护程序的布局。", L"Could not verify the invincibility routine's layout."},
    {L"无法分配无敌保护缓冲区。", L"Could not allocate memory for invincibility."},
    {L"暂时无法同步无敌保护程序。", L"Could not synchronize the invincibility routine."},
    {L"离线会话已变化，请重新启用该功能。", L"The offline session changed. Enable the feature again."},
    {L"游戏正在处理命中，请稍后重试。", L"The game is processing a hit. Try again shortly."},
    {L"离线会话已变化，请重新启用角色动作速度。", L"The offline session changed. Enable character action speed again."},
    {L"游戏正在更新角色动作，请稍后重试。", L"The game is updating character actions. Try again shortly."},
    {L"游戏帧计时与已验证的版本不符。", L"The game's frame timing differs from the verified version."},
    {L"游戏帧计时尚未就绪，请稍后重试。", L"The game's frame timer is not ready. Try again shortly."},
    {L"无法分配游戏速度参数。", L"Could not allocate the game speed parameter."},
    {L"暂时无法释放游戏速度参数，请稍后重试。", L"Could not release the game speed parameter. Try again shortly."},
    {L"游戏正在更新时间，请稍后重试。", L"The game is updating its clock. Try again shortly."},
    {L"角色动画暂不可用，动作速度正在等待恢复。", L"Character animation is temporarily unavailable. Restoring action speed is pending."},
    {L"游戏动作计时指令与已验证的版本不符。", L"The game's action timing differs from the verified version."},
    {L"无法验证离梯计时程序的布局。", L"Could not verify the ladder timing routine's layout."},
    {L"无法分配角色动作计时缓冲区。", L"Could not allocate memory for character action timing."},
    {L"暂时无法同步离梯计时程序。", L"Could not synchronize the ladder timing routine."},
    {L"原版角色效果参数尚未加载或与当前游戏版本不符。", L"The original character effect data is still loading or differs from the current game version."},
    {L"玩家原版伤害倍率与已验证参数不符。", L"The player's original damage multiplier differs from the verified settings."},
    {L"角色常驻效果的持续时间与已验证版本不符。", L"The duration of the character's persistent effects differs from the verified version."},
    {L"原版效果参数正在切换，请稍后重试。", L"The original effect data is changing. Try again shortly."},
    {L"装备参数表暂不可用，请稍后重试关闭负重清零。", L"The equipment data is temporarily unavailable. Try disabling zero equipment load again shortly."},
    {L"装备参数表尚未加载或与当前 Steam 版本不符。", L"The equipment data is still loading or differs from the supported Steam version."},
    {L"检测到异常的装备重量，未应用负重清零。", L"Invalid equipment weight detected. Zero equipment load was not applied."},
    {L"装备参数表已切换，请关闭该功能后重试。", L"The equipment data changed. Disable this feature and try again."},
    {L"装备清单尚未就绪。", L"The equipment list is still loading."},
    {L"装备槽位尚未就绪。", L"The equipment slots are still loading."},
    {L"暂时无法读取游戏的地形参数。请载入角色后再试。", L"Could not read the game's terrain settings. Load your character and try again."},
    {L"地形参数不符合已验证的游戏版本。", L"The terrain settings differ from the verified game version."},
    {L"地形减速参数已变化，请重新载入原版游戏参数后再试。", L"The terrain slowdown settings changed. Reload the original game data and try again."},
    {L"地形参数表正在切换，请稍后重试。", L"The terrain data is changing. Try again shortly."},
    {L"无法修改当前游戏的寻宝计算。", L"Could not change the game's item discovery calculation."},
    {L"无法确认寻宝计算修改已完整生效。", L"Could not verify that the item discovery calculation was fully updated."},
    {L"暂时无法读取当前游戏的寻宝计算。", L"Could not read the game's item discovery calculation."},
    {L"当前寻宝计算与已验证的游戏版本不一致。", L"The item discovery calculation differs from the verified game version."},
    {L"暂时无法读取当前游戏的寻宝加成。", L"Could not read the game's item discovery bonus."},
    {L"当前寻宝加成与已验证的游戏版本不一致。", L"The item discovery bonus differs from the verified game version."},
    {L"无法确认寻宝计算已完整更新。", L"Could not verify that the item discovery calculation was fully updated."},
    {L"无法确认寻宝加成已完整更新。", L"Could not verify that the item discovery bonus was fully updated."},
    {L"暂时无法验证游戏掉落程序的异常恢复接口。", L"Could not verify exception handling for the game's loot routine."},
    {L"游戏还在更新掉落程序，请稍后重试。", L"The game is still updating its loot routine. Try again shortly."},
    {L"暂时无法确认掉落程序的异常恢复状态。", L"Could not verify the loot routine's exception handling state."},
    {L"游戏未能更新掉落程序的异常恢复信息。", L"The game could not update exception handling for the loot routine."},
    {L"暂时无法更新掉落程序的异常恢复信息。", L"Could not update exception handling for the loot routine."},
    {L"游戏的掉落判定与已验证的版本不符。", L"The game's loot logic differs from the verified version."},
    {L"暂时无法确认游戏的掉落判定已更新。", L"Could not verify that the game's loot logic was updated."},
    {L"暂时无法读取掉落判定状态。", L"Could not read the state of the game's loot logic."},
    {L"离线会话或掉落参数已变化，请重新启用功能。", L"The offline session or loot data changed. Enable the feature again."},
    {L"游戏正在处理掉落，请稍后重试。", L"The game is processing loot drops. Try again shortly."},
    {L"暂时无法验证游戏的掉落参数表。", L"Could not verify the game's loot data."},
    {L"无法验证掉落程序的布局。", L"Could not verify the loot routine's layout."},
    {L"无法分配游戏的掉落结果缓冲区。", L"Could not allocate memory for loot results."},
    {L"暂时无法同步游戏的掉落程序。", L"Could not synchronize the game's loot routine."},
    {L"掉落表的标记与全掉落的临时标记冲突。", L"A loot table flag conflicts with a temporary flag used by the drop feature."},
    {L"掉落表中同一事件标记下的奖励数量超过游戏可处理的上限。", L"A loot table event has more rewards than the game can process."},
    {L"掉落表与已验证的游戏版本格式不符。", L"The loot table format differs from the verified game version."},
    {L"掉落表的记录范围不完整。", L"The loot table's record range is incomplete."},
    {L"掉落表的记录索引不符合已验证的布局。", L"The loot table's record index differs from the verified layout."},
    {L"掉落表含有重复的记录编号。", L"The loot table contains duplicate record IDs."},
    {L"请提供游戏可执行文件路径。", L"Provide the path to the game's executable."},
    {L"找不到游戏的简体中文或英文物品名称文件。", L"Could not find the game's Simplified Chinese or English item name files."},
    {L"无法启动物品后台任务，请稍后重试。", L"Could not start the item background task. Try again shortly."},
    {L"上一次发放仍在处理，请稍后先核对背包。", L"The previous item request is still in progress. Check your inventory before retrying."},
    {L"暂时无法核对当前角色的背包。", L"Could not verify the current character's inventory."},
    {L"无法核对当前游戏版本的物品发放入口。", L"Could not verify the item grant routine for this game version."},
    {L"游戏物品发放入口已变化，请重新启动游戏后再试。", L"The game's item grant routine changed. Restart the game and try again."},
    {L"游戏未能准备本次物品发放。", L"The game could not prepare this item request."},
    {L"游戏未能启动本次物品发放。", L"The game could not start this item request."},
    {L"已发出物品发放请求，结果暂未确认。请先检查背包。", L"The item request was sent and is awaiting verification. Check your inventory first."},
    {L"已完成发放请求，请检查游戏背包核对结果。", L"The item request completed. Check your inventory to confirm the result."},
    {L"发放前角色情况或离线状态发生变化，请重新确认。", L"The character or offline session changed before the item was added. Check the game and try again."},
    {L"游戏未确认发放，请核对背包容量和当前数量。", L"The game could not confirm the item grant. Check your inventory capacity and current quantity."},
    {L"已有一条物品发放请求正在处理。", L"An item request is already in progress."},
    {L"游戏安装位置暂不可读。", L"Could not read the game's installation path."},
    {L"当前版本的物品目录未找到可发放的这一项。", L"This item is unavailable in the catalog for the current version."},
    {L"发放数量必须至少为 1。", L"Enter an item quantity of at least 1."},
    {L"已提交发放，暂时无法核对结果。请先检查游戏背包。", L"The item request was submitted, and the result could not be verified. Check your inventory first."},
    {L"存在无法保存的快捷键。请重新设置组合键。", L"One or more shortcuts are invalid. Set the key combinations again."},
    {L"多个功能使用了同一快捷键。请为每个功能设置不同的组合。", L"Multiple features share a shortcut. Assign a different key combination to each feature."},
    {L"无法保存快捷键设置。", L"Could not save shortcut settings."},
};

constexpr wchar_t EnglishFallback[] = L"The operation failed. Check the game version and offline status, then try again.";

std::wstring TranslateError(std::wstring message)
{
    for (const auto& translation : translations) {
        if (message == translation.chinese)
            return translation.english;
    }

    const std::wstring_view text(message);
    constexpr std::wstring_view invalidData = L"无法识别物品数据文件或格式不匹配。";
    if (text.starts_with(invalidData)) {
        const auto detail = text.substr(invalidData.size());
        if (detail.empty()) return L"Unrecognized or invalid item data.";
        if (detail == L"字段边界") return L"The item data contains an out-of-bounds field.";
        return L"Could not read item data from " + std::wstring(detail) + L".";
    }

    constexpr std::wstring_view missingTable = L"找不到物品参数表 ";
    if (text.starts_with(missingTable) && text.ends_with(L"。"))
        return L"Could not find the item parameter table " + std::wstring(text.substr(missingTable.size(), text.size() - missingTable.size() - 1)) + L".";

    // Preserve diagnostic details from the standard library when they are already readable in English.
    if (!std::ranges::any_of(text, [](wchar_t character) { return character >= L'\u3400' && character <= L'\u9fff'; }))
        return message;
    return EnglishFallback;
}

} // namespace

std::wstring UiError(const char* message, UiLanguage language)
{
    const int length = message ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, message, -1, nullptr, 0) : 0;
    const auto* fallback = Tr(language, L"操作失败。请检查游戏版本与离线状态。", EnglishFallback);
    if (length <= 1) return fallback;

    std::wstring decoded(static_cast<std::size_t>(length), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, message, -1, decoded.data(), length))
        return fallback;
    decoded.pop_back();
    if (language == UiLanguage::English)
        return TranslateError(std::move(decoded));
    return decoded;
}

} // namespace dsr
