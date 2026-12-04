#ifndef FOLIO_GIT_GRAPH_H
#define FOLIO_GIT_GRAPH_H
#include <stddef.h>
#define GG_MAX 100
#define GG_PARENTS 8
#define GG_LANES 32
typedef struct {char hash[65],parents[GG_PARENTS][65],subject[256],author[96],relative[48],refs[160];int parent_count,lane,parent_lane[GG_PARENTS],parent_row[GG_PARENTS];} GitNode;
typedef struct {GitNode nodes[GG_MAX];int count,lanes;} GitGraph;
/* Input: git log --topo-order --all --format=%H%x09%P%x09%an%x09%ar%x09%D%x09%s */
int git_graph_parse(GitGraph *g,const char *text);
#endif
