// Tessera Studio - what the words of block states mean, for people who read Chinese ("facing" -> "朝向").
#pragma once

#include "StudioText.h"

#include <string>
#include <unordered_map>

namespace tessera::studio {

// Empty: a word that is not in the list (or the interface is English, where the word says it itself).
inline std::string stateWord(std::string const& word) {
    struct Two { char const *hant, *hans; };
    static std::unordered_map<std::string, Two> const words = {
        // properties
        {"facing", {"朝向", "朝向"}}, {"axis", {"軸向", "轴向"}}, {"face", {"貼在哪一面", "贴在哪一面"}}, {"half", {"上半或下半", "上半或下半"}},
        {"lit", {"點亮", "点亮"}}, {"powered", {"收到紅石訊號", "收到红石信号"}}, {"power", {"訊號強度", "信号强度"}}, {"open", {"打開", "打开"}},
        {"waterlogged", {"含水", "含水"}}, {"hinge", {"門軸在哪邊", "门轴在哪边"}}, {"shape", {"形狀", "形状"}}, {"type", {"種類", "种类"}},
        {"age", {"生長階段", "生长阶段"}}, {"level", {"等級或高度", "等级或高度"}}, {"rotation", {"旋轉方向", "旋转方向"}}, {"part", {"哪一部分", "哪一部分"}},
        {"occupied", {"有人使用", "有人使用"}}, {"extended", {"伸出", "伸出"}}, {"triggered", {"被觸發", "被触发"}}, {"enabled", {"啟用", "启用"}},
        {"hanging", {"懸掛", "悬挂"}}, {"attached", {"已連接", "已连接"}}, {"attachment", {"安裝方式", "安装方式"}}, {"delay", {"延遲", "延迟"}},
        {"locked", {"鎖定", "锁定"}}, {"mode", {"模式", "模式"}}, {"inverted", {"反相", "反相"}}, {"note", {"音高", "音高"}}, {"instrument", {"音色", "音色"}},
        {"snowy", {"有積雪", "有积雪"}}, {"persistent", {"不會自然消失", "不会自然消失"}}, {"distance", {"離原木多遠", "离原木多远"}}, {"stage", {"階段", "阶段"}},
        {"moisture", {"濕潤程度", "湿润程度"}}, {"layers", {"層數", "层数"}}, {"candles", {"蠟燭數量", "蜡烛数量"}}, {"pickles", {"海鞘數量", "海泡菜数量"}},
        {"eggs", {"蛋的數量", "蛋的数量"}}, {"bites", {"被吃了幾口", "被吃了几口"}}, {"honey_level", {"蜂蜜量", "蜂蜜量"}}, {"signal_fire", {"訊號火", "信号火"}},
        {"in_wall", {"嵌在牆裡", "嵌在墙里"}}, {"up", {"上", "上"}}, {"down", {"下", "下"}}, {"conditional", {"條件制約", "条件制约"}}, {"orientation", {"朝向", "朝向"}},
        {"berries", {"有漿果", "有浆果"}}, {"has_book", {"有書", "有书"}}, {"charges", {"充能次數", "充能次数"}}, {"crafting", {"正在合成", "正在合成"}},
        // values
        {"true", {"是", "是"}}, {"false", {"否", "否"}}, {"north", {"北", "北"}}, {"south", {"南", "南"}}, {"east", {"東", "东"}}, {"west", {"西", "西"}},
        {"none", {"無", "无"}}, {"side", {"側邊", "侧边"}}, {"low", {"矮", "矮"}}, {"tall", {"高", "高"}}, {"left", {"左", "左"}}, {"right", {"右", "右"}},
        {"top", {"上半", "上半"}}, {"bottom", {"下半", "下半"}}, {"upper", {"上半", "上半"}}, {"lower", {"下半", "下半"}}, {"double", {"兩層", "两层"}}, {"single", {"單個", "单个"}},
        {"floor", {"地面", "地面"}}, {"wall", {"牆面", "墙面"}}, {"ceiling", {"天花板", "天花板"}}, {"head", {"床頭", "床头"}}, {"foot", {"床尾", "床尾"}},
        {"straight", {"直的", "直的"}}, {"inner_left", {"內角（左）", "内角（左）"}}, {"inner_right", {"內角（右）", "内角（右）"}},
        {"outer_left", {"外角（左）", "外角（左）"}}, {"outer_right", {"外角（右）", "外角（右）"}}, {"compare", {"比較", "比较"}}, {"subtract", {"相減", "相减"}},
        {"normal", {"一般", "一般"}}, {"sticky", {"黏性", "粘性"}},
    };
    if (language() == Lang::En) return {};
    auto const it = words.find(word);
    return it == words.end() ? std::string{} : language() == Lang::Hans ? it->second.hans : it->second.hant;
}

} // namespace tessera::studio
