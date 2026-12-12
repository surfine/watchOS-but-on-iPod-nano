/* ngsl_dis — print a shader's ngsl program (instructions, fast opcodes, interface). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ngsl.h"
static const char *N[] = { "END","MOV","SWZ","JMP","JZ","JNZ","CALL","RET","DISCARD","ADD","SUB","MUL","DIV","DIVI","MIN","MAX","POW","ATAN2","STEP","MOD",
 "LT","LE","GT","GE","EQ","NE","AND","OR","XOR","NEG","NOT","ABS","SIGN","FLOOR","CEIL","FRACT","SQRT","ISQRT","EXP","LOG","EXP2","LOG2","SIN","COS","TAN",
 "ASIN","ACOS","ATAN","RAD","DEG","TOINT","TOBOOL","CLAMP","MIX","SSTEP","DOT","LEN","DIST","NORM","CROSS","REFLECT","REFRACT","FACEFWD","ALLEQ","ANY","ALL",
 "MATVEC","VECMAT","MATMAT","LDX","STX","TEX2D","TEXCUBE" };
int main(int c, char **v) {
    FILE *f = fopen(v[1], "rb"); fseek(f, 0, 2); long n = ftell(f); fseek(f, 0, 0); char *s = malloc(n + 1); fread(s, 1, n, f); s[n] = 0;
    ngsl_shader *sh = ngsl_compile(strstr(v[1], ".f.") ? 1 : 0, s);
    printf("ok %d ncode %d nregs %d entry %d phash %016llx fragcolor %d fragcoord %d\n", sh->ok, sh->ncode, sh->nregs, sh->entry, (unsigned long long)sh->phash, sh->fragcolor_off, sh->fragcoord_off);
    const ngsl_var *L[3] = { sh->attribs, sh->uniforms, sh->varyings }; int K[3] = { sh->nattribs, sh->nuniforms, sh->nvaryings };
    for (int j = 0; j < 3; j++) for (int i = 0; i < K[j]; i++) printf("  %s %s off %d x %d\n", j == 0 ? "attr" : j == 1 ? "unif" : "vary", L[j][i].name, L[j][i].off, L[j][i].count * L[j][i].esize);
    for (int i = 0; i < sh->ncode; i++) { const ngsl_ins *I = &sh->code[i];
        printf("%3d x%-2d %-7s n%d fa%d fb%d d%d a%d b%d c%d\n", i, sh->xop ? sh->xop[i] : -1, I->op < 73 ? N[I->op] : "?", I->n, I->fa, I->fb, I->d, I->a, I->b, I->c); }
    return 0;
}
