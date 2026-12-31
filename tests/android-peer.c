// NDK Clang, freestanding. A wide prototype in a separate object supplies or
// observes all register bits without relying on the C compiler's extension rules.
typedef unsigned long Word;
typedef Word (*RawCallback)(Word, Word, Word);
typedef Word (*RawUnary)(Word);
extern Word widen(Word), from_short(Word), from_byte(Word), from_half(Word);
extern Word has(void*), forward_byte(void), forward_half(void), forward_word(void);
extern RawCallback get_callback(void);
extern Word invoke(RawCallback);
extern RawUnary get_byte(void), get_word(void);
extern Word invoke_byte(RawUnary), invoke_word(RawUnary);
extern int imports(void), copied(int);
typedef Word (*Wide)(Word, Word, Word, Word, Word, Word, Word, Word, Word);
extern Word stack_word(Word, Word, Word, Word, Word, Word, Word, Word, Word);
extern Word dispatch_wide(Wide, Word);

#define DIRTY 0xabcdef1200000000ul
Word YGNodeHasBaselineFunc(void *p) { return DIRTY | 0xffffff00ul | (p != 0); }
Word byte_result(void) { return DIRTY | 0x123400fd; }
Word half_result(void) { return DIRTY | 0x1234fffa; }
Word word_result(void) { return DIRTY | 0x80000002; }
static Word peer_byte(Word x) { return x == 0xfffffffdul ? DIRTY | 0x432100fc : 8; }
static Word peer_word(Word x) { return x == 0x80000002ul ? DIRTY | 0x80000003 : 8; }
Word peer(Word a, Word b, Word c) {
    return a == 0xfffffffdul && b == 65530 && c == 0x80000002ul ? DIRTY | 0x4321ffd6 : 8;
}

int main(void) {
    if (stack_word(1, 2, 3, 4, 5, 6, 7, 8, DIRTY | 6) != 42 || dispatch_wide(stack_word, 6) != 42)
        return 255;
    int errors = 0;
    if (widen(DIRTY | 0x80000002) != 0x80000002ul) errors |= 1;
    if (from_short(DIRTY | 0x2222ffd6) != 0xffffffd6ul ||
        from_byte(DIRTY | 0x222200fd) != (Word)-3 ||
        from_half(DIRTY | 0x2222fffa) != 65530) errors |= 2;
    if (has(0) != 0 || has((void*)1) != 1) errors |= 4;
    if (forward_byte() != 0xfffffffdul || forward_half() != 65530 ||
        forward_word() != 0x80000002ul) errors |= 8;
    if (get_callback()(DIRTY | 0x234500fd, DIRTY | 0x1234fffa, DIRTY | 0x80000002) != 0xffffffd6ul ||
        get_byte()(DIRTY | 0x123400fd) != 0xfffffffcul ||
        get_word()(DIRTY | 0x80000002) != 0x80000003ul) errors |= 16;
    if (invoke(peer) != 0xffffffd6ul || invoke_byte(peer_byte) != 0xfffffffcul ||
        invoke_word(peer_word) != 0x80000003ul) errors |= 32;
    if (!imports()) errors |= 64;
    if (!copied(0) || !copied(1)) errors |= 128;
    return errors;
}
