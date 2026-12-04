#include "git_graph.h"
#include <assert.h>
#include <string.h>
#define A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define C "cccccccccccccccccccccccccccccccccccccccc"
#define D "dddddddddddddddddddddddddddddddddddddddd"
int main(void){GitGraph g;assert(!git_graph_parse(&g,A "\t" B " " C "\tAvery\t10 min ago\tHEAD -> feature-ui\tmerge\n" B "\t" D "\tmain\n" C "\t" D "\tfeature\n" D "\t\troot\n"));assert(g.count==4&&g.lanes==2&&g.nodes[0].parent_row[0]==1&&g.nodes[0].parent_row[1]==2&&g.nodes[2].parent_row[0]==3);assert(g.nodes[0].parent_lane[0]!=g.nodes[0].parent_lane[1]);assert(!strcmp(g.nodes[0].author,"Avery")&&!strcmp(g.nodes[0].refs,"HEAD -> feature-ui"));assert(git_graph_parse(&g,"invalid\n")<0);return 0;}
