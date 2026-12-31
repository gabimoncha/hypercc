struct [[mobile::export]] Layout {
    int parent;
    int inset;
    int invoke() const noexcept { return parent - 2 * inset; }
};

[[mobile::export]] double scale(double value, float factor) noexcept {
    return value * factor;
}

[[mobile::export]] int addRow(int total, int value) noexcept {
    return total + value;
}
