// Fuzz test: random and mutated input through the parsers, built with AddressSanitizer + UBSan by scripts/fuzz.sh.
// Any memory error or undefined behaviour aborts with a report. Argument: number of rounds (default as below).
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include "brands.h"
using namespace brands;
static std::mt19937 R(777);
int main(int argc,char** argv){long N=argc>1?atol(argv[1]):400000;
 for(long it=0;it<N;it++){uint8_t b[96];size_t n=R()%96;for(size_t i=0;i<n;i++)b[i]=(uint8_t)R();
  if(it%5==0&&n){static const uint8_t hd[]={0x68,0x4D,0xF0,0xA9,0xD0,0xD1,0xD2,0xD3,0xE0,0xFD};b[0]=hd[R()%10];if(n>1&&R()%2)b[1]=(uint8_t)(R()%32);}
  Reading r;pitpat::parse(b,n,r);sperax::parseTelemetry(b[0],b+1,n?n-1:0,r);domyos::parse(b,n,r);
  static domyos::Joiner j;j.feed(b,n,r);spirit::parse(b,n,r);nautilus::parse(b,n,r);
  uint8_t rep[64];size_t rl=0;echelon::handle(b,n,R()%2,r,rep,rl);uint8_t u[8];echelon::unlockAnswer(b,n,u);
  uint8_t x=0;eslinker::handle(b,n,R()%2,r,x);eslinker::crc8(b,n);
  uint8_t fr[64];sperax::frame(b[0],b,n,fr,(size_t)(R()%64));static sperax::Assembler as;as.feed(b,n,[&](uint8_t c,const uint8_t* dd,size_t dn){sperax::parseTelemetry(c,dd,dn,r);});
  std::string nm((const char*)b,n<24?n:24);bool s4;bool es;spirit::Model m;
  pitpat::isName(nm.c_str());sperax::isName(nm.c_str());domyos::isName(nm.c_str());spirit::isName(nm.c_str(),m);
  nautilus::isName(nm.c_str());echelon::isName(nm.c_str(),s4);eslinker::isName(nm.c_str(),es);unsupportedBrand(nm.c_str());}
 printf("brands: %ld random frames and names through every decoder\n",N);}
