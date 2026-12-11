/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "game.h"
#include <assert.h>
#include <stdio.h>
static unsigned seed=1;
unsigned pinstant_game_seed(void){return seed++;}
int main(void){
 const int sizes[]={9,16,24},counts[]={10,40,99};
 for(int difficulty=0;difficulty<3;difficulty++)for(int run=0;run<32;run++){
  int n=sizes[difficulty],mines=counts[difficulty];
  assert(!gameInit(n,mines));assert(gameGetFlagsLeft()==mines);
  const int *b=gameGetBoard();int first=0,count=0;
  while(!CHECK_MINE(b[first]))first++;
  gameFlagCell(first%n,first/n);assert(gameGetFlagsLeft()==mines-1);
  gameFlagCell(first%n,first/n);assert(gameGetFlagsLeft()==mines);
  gameClearCell(-1,0);gameClearCell(n,n);gameFlagCell(0,n);
  gameClearCell(first%n,first/n);
  assert(gameGetState()==STATE_GOING&&!CHECK_MINE(b[first])&&CHECK_CLEAR(b[first]));
  for(int i=0;i<n*n;i++)count+=CHECK_MINE(b[i]);assert(count==mines);
  for(int i=0;i<n*n;i++){
   if(CHECK_MINE(b[i]))gameFlagCell(i%n,i/n);else gameClearCell(i%n,i/n);
  }
  assert(gameGetState()==STATE_WON&&gameGetFlagsLeft()==0);
  gameClearCell(first%n,first/n);assert(gameGetState()==STATE_WON);
  gameDestroy();gameDestroy();assert(!gameGetBoard());
 }
 assert(gameInit(0,10)<0&&gameInit(9,81)<0);
 puts("MINES RULES PASS: 96 fields, flag budgets, bounds, safe first mine reveal, mine conservation, wins and repeated destruction");
 return 0;
}
