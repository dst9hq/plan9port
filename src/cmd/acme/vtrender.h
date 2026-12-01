typedef struct Vtrender Vtrender;

Vtrender *vtrendernew(void (*)(const char *, size_t, void *), void *);
void vtrenderfree(Vtrender *);
void vtrendersize(Vtrender *, int, int);
void vtrenderinvalidate(Vtrender *);
void vtrenderdraw(Vtrender *, Rectangle, Font *, int);
void vtrenderfeed(Vtrender *, const char *, int);
void vtrenderkey(Vtrender *, Rune);
void vtrenderpaste(Vtrender *, const char *, int);
void vtrenderdone(Vtrender *);
