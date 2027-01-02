// Fuzz test: random and mutated input through the parsers, built with AddressSanitizer + UBSan by scripts/fuzz.sh.
// Any memory error or undefined behaviour aborts with a report. Argument: number of rounds (default as below).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include "workout.h"
#include "fit_workout.h"
#include "safety.h"
#include "ftms.h"
#include "fitshow.h"
static std::mt19937 R(12345);
static const char* seeds[] = {
 "name: X\n5:00 5 1\nrepeat 6\n 1:00 9\n 2:00 5.5\nend\n10:00 6-8 2-6\n1km 10\n20:00 hr 135 max 8\n200m - 3.5\n",
 "<workout_file><workout><Warmup Duration=\"300\" PowerLow=\"0.5\" PowerHigh=\"0.8\"/><SteadyState Duration=\"60\" Power=\"1.1\"/><IntervalsT Repeat=\"4\" OnDuration=\"30\" OffDuration=\"30\" OnPower=\"1.2\" OffPower=\"0.6\"/></workout></workout_file>",
 "<rows><row duration=\"00:05:00\" speed=\"8\" inclination=\"1\"/><row duration=\"00:01:00\" speed=\"12\" inclination=\"-2\"/></rows>",
 "repeat 3\nrepeat 2\n0:01 1\nend\nend\n"};
static std::string mutate(std::string s){int n=1+R()%6;const char al[]="0123456789:-.km hrepatnd\n<>=\"/ maxwor_\t#";
 for(int i=0;i<n;i++){int op=R()%4;size_t p=s.empty()?0:R()%s.size();
  if(op==0&&!s.empty())s.erase(p,1+R()%3);else if(op==1)s.insert(p,1,al[R()%(sizeof(al)-1)]);
  else if(op==2&&!s.empty())s[p]=(char)(R()%256);else s.insert(p,s.substr(R()%(s.size()+1),R()%8));}
 if(s.size()>20000)s.resize(20000);return s;}
int main(int argc,char** argv){long N=argc>1?atol(argv[1]):200000;long ok=0;
 for(long it=0;it<N;it++){std::string t=mutate(seeds[it%4]);if(it%7==0)t=mutate(t);
  workout::Program p;std::string e;
  if(workout::parse(t,10.0f,p,e)){ok++;std::vector<uint8_t> f;std::string fe;bridge::fitWorkout(p,1797000000,f,fe);
   workout::Runner r;r.begin(&p,5,0);for(int k=0;k<50&&!r.done();k++){r.tick(1000+R()%60000,(float)(R()%200)/10,(int)(R()%200),18);if(k%17==0)r.skip();}}}
 for(long it=0;it<N*3/2;it++){uint8_t b[64];size_t n=R()%64;for(size_t i=0;i<n;i++)b[i]=(uint8_t)R();
  ftms::TreadmillData td;ftms::parseTreadmillData(b,n,td);float a,c,d;ftms::parseSpeedRange(b,n,a,c,d);ftms::parseInclineRange(b,n,a,c,d);
  ftms::Features fe;ftms::parseFeatures(b,n,fe);char txt[512];ftms::formatTreadmillData(td,txt,sizeof txt);uint8_t o[64];
  ftms::withHeartRate(b,n,120,o,(size_t)(R()%64));ftms::withIncline(b,n,(float)(R()%401)/10.0f,o,(size_t)(R()%64));ftms::withPower(b,n,10,200,o,(size_t)(R()%64));
  fitshow::Status st;fitshow::parseStatus(b,n,st);fitshow::isValidFrame(b,n);fitshow::setStatusHeartRate(b,n,99);fitshow::setStatusIncline(b,n,(int8_t)(R()%41));fitshow::setTargetIncline(b,n,(int8_t)R());
  uint8_t fr[80];fitshow::buildFrame(b,n,fr,(size_t)(R()%80));char hx[200];fitshow::toHex(b,n,hx,(size_t)(R()%200));}
 for(long it=0;it<N;it++){char o[48],h[24];for(auto& c:o)c=(char)(1+R()%255);for(auto& c:h)c=(char)(1+R()%255);o[R()%48]=0;h[R()%24]=0;
  if(it%3==0)memcpy(o,"http://",7);o[47]=0;h[23]=0;safety::sameSite(o,h);int z=safety::zwiftIncline((int16_t)R(),(int)(R()%400)-100,(int)(R()%40)-5);if(z<0)abort();}
 printf("programs: %ld of %ld mutated inputs parsed; %ld random FTMS/FitShow frames\n",ok,N,N*3/2);}
