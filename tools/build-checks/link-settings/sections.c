// A variable in a section of its own is initialized data for the compiler, even
// without a value, unless the section says nobits.
__attribute__((section(".mydata"))) int in_mydata[4] = {1, 2, 3, 4};
__attribute__((section("named"))) int in_named = 5;
__attribute__((section(".mybss"))) int in_mybss[3];
__attribute__((section(".mynobits,\"aw\",@nobits#"))) int in_nobits[3];
int data = 6;
#ifdef BIG
char bss[BIG];
#else
char bss[4];
#endif

__attribute__((section(".start"))) int _start() {
    return in_mydata[bss[0]] + in_named + in_mybss[0] + in_nobits[0] + data;
}
