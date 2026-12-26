// 8x8 像素字体接入。字体数据来自 third_party/font8x8（Public Domain）。
#include "../third_party/font8x8/font8x8_basic.h"

namespace probe {

// 每行一个字节，bit0 为最左像素，row0 为最上行
unsigned char font8x8Row(int codepoint, int row) {
    return font8x8_basic[codepoint & 0x7F][row & 7];
}

}  // namespace probe
