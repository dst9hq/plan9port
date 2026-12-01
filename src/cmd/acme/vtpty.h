typedef struct Vtlaunch Vtlaunch;
typedef struct Vtpty Vtpty;

Vtlaunch *vtptyprepare(char*, char**);
/* vtptyopen consumes the launch request, including on failure. */
Vtpty	*vtptyopen(Vtlaunch*, int, int);
/* The worker reads until this returns zero. The UI frees the session after EOF. */
int	vtptyread(Vtpty*, char*, int);
int	vtptywrite(Vtpty*, const char*, int);
void	vtptysize(Vtpty*, int, int);
void	vtptyhangup(Vtpty*);
void	vtptyfree(Vtpty*);
