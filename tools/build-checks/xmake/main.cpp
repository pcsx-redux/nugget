// The constructor only runs with the C++ startup code, which nobody asked for by name.
extern "C" int constructed;
int constructed;

struct Constructed {
    Constructed() { constructed = 42; }
} object;

#ifdef BIG
char big[BIG];
int main() { return big[constructed]; }
#else
int main() { return constructed; }
#endif
