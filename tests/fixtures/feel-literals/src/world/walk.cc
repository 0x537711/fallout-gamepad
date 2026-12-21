/* Fixture for tools/check-feel-literals.sh (not compiled). 3 literals must be reported. */
#include <cstdint>

static const char kName[] = "walk 4 hexes"; /* in a string: ignored */
int32_t lookahead(double deflection) {      // int32_t and comments: ignored, 2.5 too
    char buf[64];                           /* allowlisted with a reason */
    (void)buf;
    int a = 0, b = 1;                                       /* trivial */
    double ahead = 4;                                       /* REPORTED */
    double run = deflection >= 0.75f;                       /* REPORTED */
    return static_cast<int32_t>(ahead * run * 120) + a + b; /* REPORTED */
}
