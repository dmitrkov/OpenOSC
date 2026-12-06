#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>
#include <cstring>

namespace openosc::ui {
// An on-screen keyboard for a short ASCII text (the Wi-Fi password, fork): three layers of 4 x 10 keys
// that together hold every printable ASCII character. The arrows move the selection (wrapping), MENU
// adds the selected character, F1 changes the layer, F2 deletes the last character.
class Keyboard {
public:
    enum class Layer : uint8_t { Lower, Upper, Symbols, Count };
    static constexpr unsigned Columns = 10, Rows = 4, Keys = Columns * Rows, Capacity = companion::PasswordBytes;

    char key(unsigned index) const { return Layers[unsigned(layer_)][index % Keys]; }
    unsigned selected() const { return selected_; }
    Layer layer() const { return layer_; }
    const char *text() const { return text_; }
    unsigned length() const { return length_; }

    void move(int columns, int rows) {
        const unsigned column = unsigned(int(selected_ % Columns + Columns) + columns % int(Columns)) % Columns;
        const unsigned row = unsigned(int(selected_ / Columns + Rows) + rows % int(Rows)) % Rows;
        selected_ = uint8_t(row * Columns + column);
    }
    bool add() {
        if (length_ >= Capacity) return false;
        text_[length_++] = key(selected_);
        text_[length_] = '\0';
        return true;
    }
    bool erase() {
        if (!length_) return false;
        text_[--length_] = '\0';
        return true;
    }
    void nextLayer() { layer_ = Layer((unsigned(layer_) + 1) % unsigned(Layer::Count)); }
    // Empties the text (overwriting it) and returns to the first layer and key.
    void clear() {
        std::memset(text_, 0, sizeof text_);
        length_ = 0;
        selected_ = HomeKey;
        layer_ = Layer::Lower;
    }
    // What F1 shows: the layer it goes to next.
    const char *nextLayerName() const {
        static constexpr const char *names[] = {"ABC", "#+=", "abc"};
        return names[unsigned(layer_) % 3];
    }

private:
    static constexpr uint8_t HomeKey = Columns; // 'q'.
    static constexpr const char *Layers[unsigned(Layer::Count)] = {
        "1234567890" "qwertyuiop" "asdfghjkl-" "zxcvbnm_.@",
        "1234567890" "QWERTYUIOP" "ASDFGHJKL-" "ZXCVBNM_.@",
        "!\"#$%&'()*" "+,-./:;<=>" "?@[\\]^_`{|" "}~ !?#$%&*",
    };
    char text_[Capacity + 1]{};
    uint8_t length_ = 0, selected_ = HomeKey;
    Layer layer_ = Layer::Lower;
};
} // namespace openosc::ui
