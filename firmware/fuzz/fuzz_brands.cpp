// Fuzz test: random and mutated input through the parsers, built with AddressSanitizer + UBSan by scripts/fuzz.sh.
// Any memory error or undefined behaviour aborts with a report. Argument: number of rounds (default as below).
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include "brands.h"
using namespace brands;
static std::mt19937 R(777);
static std::string nm0(const uint8_t* b,size_t n){return std::string((const char*)b,n<24?n:24);}
int main(int argc,char** argv){long N=argc>1?atol(argv[1]):400000;
 for(long it=0;it<N;it++){uint8_t b[96];size_t n=R()%96;for(size_t i=0;i<n;i++)b[i]=(uint8_t)R();
  if(it%5==0&&n){static const uint8_t hd[]={0x68,0x4D,0xF0,0xA9,0xD0,0xD1,0xD2,0xD3,0xE0,0xFD,0x5B,0xFA,0xF5};b[0]=hd[R()%13];if(b[0]==0x5B&&n>2)b[1]=(uint8_t)(n-3),b[n-1]=0x5D;if(b[0]==0xFD&&n>2)b[1]=(uint8_t)(n-2),b[n-1]=0xFE;if(n>1&&R()%2)b[1]=(uint8_t)(R()%32);}
  Reading r;pitpat::parse(b,n,r);sperax::parseTelemetry(b[0],b+1,n?n-1:0,r);domyos::parse(b,n,r);
  static domyos::Joiner j;j.feed(b,n,r);spirit::parse(b,n,r);nautilus::parse(b,n,r);
  uint8_t rep[64];size_t rl=0;echelon::handle(b,n,R()%2,r,rep,rl);uint8_t u[8];echelon::unlockAnswer(b,n,u);
  uint8_t x=0;eslinker::handle(b,n,R()%2,r,x);eslinker::crc8(b,n);
  sperax::parseP3(0x19,b,n,r);rz::parse(b,n,r);fitime::parseGfit(b,n,r);fitime::parseHnk(b,n,r);
  truetm::parse(b,n,(truetm::Kind)(R()%3),r);lifespan::parse(b,n,(lifespan::Query)(0x80+R()%12),r);
  focus::parse(b,n,r);pafers::parse(b,n,r);{uint8_t q[24];focus::frame(b[0],b,n,q,(size_t)(R()%24));
  focus::control(b[0],(uint16_t)R(),(int)(R()%60)-20,q);pafers::speed((uint16_t)R(),q);lifespan::speed((uint16_t)R(),q);}
  {static octane::Assembler oa;oa.feed(b,n,r);octane::parseFrame(b,n,r);uint8_t kr[8];size_t kl=0;kickrun::handle(b,n,kr,kl);
   uint8_t ko[8];kickrun::speed((uint16_t)R(),R()%2,ko);int kt;ks1234::isName(nm0(b,n).c_str(),kt);}
    {brands::Reading br;for(int k=0;k<5;k++){bowflex::parse((bowflex::Kind)k,true,b,n,br);bowflex::parse((bowflex::Kind)k,false,b,n,br);}}
  {ifit::Values iv;ifit::parse((const char*)b,n,iv);}
  {rsc::Data rd;rsc::parse(b,n,rd);int16_t pw;rsc::parsePower(b,n,pw);}
  static sole::Info si;size_t sl=0;sole::handle(b,n,r,si,rep,sl);
  uint8_t o[200];merach::frame(b,n,o,(size_t)(R()%120));rz::command(b[0],b[1%96],b,n,o,(size_t)(R()%120));
  merach::speedIncline((uint16_t)R(),(int)(R()%200)-50,o);rz::speedIncline((uint16_t)R(),(int)(R()%200)-50,o,sizeof(o));
  fitime::hnkSpeed((uint16_t)R(),(int)(R()%200)-50,o);sperax::runFrame(b[0],(uint16_t)R(),(int)(R()%200)-50,o,sizeof(o));
  static ks1234::Lines kl;static ks1234::State ks;kl.feed(b,n,[&](const char* t){ks1234::parseProps(t,r,ks);});
  {char t[100];size_t tn=n<99?n:99;for(size_t i=0;i<tn;i++)t[i]=(char)(b[i]?b[i]:' ');t[tn]=0;
   if(R()%2){std::string p="props ";p+=t;ks1234::parseProps(p.c_str(),r,ks);}
   size_t en=ks1234::encode(t,o,sizeof(o));kl.feed(o,en,[&](const char* l){ks1234::parseProps(l,r,ks);});}
  uint8_t fr[64];sperax::frame(b[0],b,n,fr,(size_t)(R()%64));static sperax::Assembler as;as.feed(b,n,[&](uint8_t c,const uint8_t* dd,size_t dn){sperax::parseTelemetry(c,dd,dn,r);});
  std::string nm((const char*)b,n<24?n:24);bool s4;bool es;spirit::Model m;
  pitpat::isName(nm.c_str());sperax::isName(nm.c_str());domyos::isName(nm.c_str());spirit::isName(nm.c_str(),m);
  nautilus::isName(nm.c_str());echelon::isName(nm.c_str(),s4);eslinker::isName(nm.c_str(),es);sperax::isP3Name(nm.c_str());rz::isName(nm.c_str());
  fitime::isHnkName(nm.c_str());sole::isName(nm.c_str());{truetm::Kind tk;truetm::isName(nm.c_str(),tk);}
  lifespan::isName(nm.c_str());focus::isName(nm.c_str());pafers::isName(nm.c_str());octane::isName(nm.c_str());kickrun::isName(nm.c_str());unsupportedBrand(nm.c_str());}
 printf("brands: %ld random frames and names through every decoder\n",N);}
