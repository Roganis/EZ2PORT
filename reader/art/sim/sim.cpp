// SPDX-License-Identifier: GPL-3.0-or-later
// The reader's interface on a PC: plays through every screen, checks after every picture that the panel shows exactly
// what a drawing from nothing would, and says what each scene asks of the wire. sim FOLDER OUTDIR [film]: every picture as raw rgb24 in OUTDIR/film.rgb too
#include "../../main/gfx.h"
#include "../../main/ui.h"
#include "../../main/gameopts.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <functional>
using namespace std;
static vector<uint8_t> load(const char*p){FILE*f=fopen(p,"rb");if(!f){perror(p);exit(1);}vector<uint8_t>v;uint8_t b[65536];size_t n;while((n=fread(b,1,65536,f))>0)v.insert(v.end(),b,b+n);fclose(f);return v;}
static uint16_t panel[GW*GH],buf[2][GFX_BLOCK+8];static int at;static uint16_t*nextbuf(int){return buf[at^=1];}
static int lasty,backs;static void put(int x,int y,int w,int h,const uint16_t*p){if(y<lasty)backs++;lasty=y;for(int j=0;j<h;j++)for(int i=0;i<w;i++)panel[(y+j)*GW+x+i]=__builtin_bswap16(p[j*w+i]);}
static FILE*film;static string dir;static int bad,frames;static struct{int n,cost,max,late,lates;}st;static bool keep=false;
static game_opts_t opts;static vector<function<void()>>later;static string calls;static bool lifts;
static int rowid(int i){return i<2?i:i-1;}
static bool ranked=true;static int nrow,nhot;static UiRankRow songs(int i){static const char*N[]={"A Song With A Rather Long Name","Second Song","10,000,000,000","Song 4","Song 5","Song 6","The Seventh","Eight","Song Nine","Tenth"};
 UiRankRow r={"",i<nhot,i%4,20-i%nhot/2,9987-i*113,0};snprintf(r.song,sizeof r.song,"%s",N[i%10]);r.pts=r.level*r.ach/100;return r;}
static void rows(){static UiOption o[OPT_COUNT+1];for(int i=0;i<=OPT_COUNT;i++){if(i==2){o[i]={"COVER, COMBO","OFF",true,true,true};continue;}auto id=(game_opt_id_t)rowid(i);int s=gameopts_code_slot(id,opts.v[id]);o[i]={gameopts_label(id),gameopts_value_label(id,opts.v[id]),s<=0,s>=gameopts_slot_count(id)-1,false};}ui_options(o,OPT_COUNT+1);}
static void frame(){auto l=move(later);later.clear();for(auto&f:l)f();ui_frame();lasty=-1;auto s=gfx_end(nextbuf,put);int c=s.px+65*s.rects;st.n++;st.cost+=c;if(c>st.max)st.max=c;st.late+=s.late;st.lates+=s.late>0;frames++;
 if(!s.late){static uint16_t all[GW*GH];gfx_compose({0,0,GW,GH},all);int d=0,fx=0,fy=0;for(int i=0;i<GW*GH;i++)if(all[i]!=panel[i]){if(!d){fx=i%GW;fy=i/GW;}d++;}if(d&&bad++<10)printf("BAD picture %d: %d pixels are not as drawn, first %d,%d\n",frames,d,fx,fy);}
 if(keep){static uint8_t o[GW*GH*3];for(int i=0;i<GW*GH;i++){int v=panel[i];o[i*3]=(v>>11)*255/31;o[i*3+1]=(v>>5&63)*255/63;o[i*3+2]=(v&31)*255/31;}fwrite(o,1,sizeof o,film);}}
static void run(int n){while(n--)frame();}
static void scene(const char*n){if(st.n)printf("  mean %5d  max %5d of 41700, %d pictures finished late\n",st.cost/st.n,st.max,st.lates);st={};if(n)printf("%-22s",n);}
static void tap(int x,int y,int hold=5){ui_touch(true,x,y);for(int i=0;i<hold;i++){frame();ui_touch(true,x,y);}ui_touch(false,x,y);frame();}
static void swipe(int x,int y0,int y1,int n,int rest=0){for(int i=0;i<=n;i++){ui_touch(true,x,y0+(y1-y0)*i/n);frame();}for(int i=0;i<rest;i++){ui_touch(true,x,y1);frame();}ui_touch(false,x,y1);frame();}
static void shot(const char*n){FILE*f=fopen((dir+"/"+n+".ppm").c_str(),"wb");fprintf(f,"P6 %d %d 255\n",GW,GH);for(int v:panel){uint8_t c[3]={(uint8_t)((v>>11)*255/31),(uint8_t)((v>>5&63)*255/63),(uint8_t)((v&31)*255/31)};fwrite(c,3,1,f);}fclose(f);}
static void want(const char*c){if(calls!=c){bad++;printf("BAD: wanted [%s], got [%s]\n",c,calls.c_str());}calls.clear();}
int main(int c,char**v){string root=v[1];dir=v[2];auto as=load((root+"/main/assets.bin").c_str());if(c>3){keep=true;film=fopen((dir+"/film.rgb").c_str(),"wb");}
 gfx_init(as.data());gameopts_defaults(&opts);
 ui_init({[]{calls+="no ";},[](const char*n,const char*p){calls+=string("create:")+n+":"+p+" ";string N=n;later.push_back([N]{ui_session(N.c_str(),0,"");});},[](const char*p){calls+=string("pin:")+p+" ";string P=p;if(P!="1509"){later.push_back([]{ui_pin_bad("wrong PIN \xe2\x80\x94 2 left");});}else later.push_back([]{ui_session("PLAYER",128,"my song  812400  #2");});},[]{calls+="cancel ";},[](int r,int d){calls+="step:"+to_string(r)+":"+to_string(d)+" ";later.push_back([=]{gameopts_step(&opts,(game_opt_id_t)rowid(r),d);rows();});},[]{calls+="done ";},[]{calls+="out ";later.push_back([]{ui_signed_out();});},[](int s){calls+="side:"+to_string(s)+" ";},[](int at){calls+="rank:"+to_string(at)+" ";if(ranked)later.push_back([at]{for(int i=at;i<at+4&&i<nrow;i++)ui_rank_row(i,songs(i));});},[](const UiCover*c,int th,int ju){calls+="cover:"+to_string(c->on)+":"+to_string(c->skin)+":"+to_string(c->at);if(c[1].on||lifts)calls+="/"+to_string(c[1].on)+":"+to_string(c[1].skin)+":"+to_string(c[1].at);if(th)calls+="~"+to_string(th);if(ju)calls+="^"+to_string(ju);calls+=" ";}});
 rows();ui_status("field on, no card",false);run(6);
 scene("waiting");run(360);shot("1_card");
 scene("an unknown card");ui_card("04:A2:3B:91","MIFARE Ultralight","");run(70);shot("2_prompt");
 scene("not now");tap(120,290);want("no ");run(60);shot("3_unnamed");
 scene("recent and back");tap(120,300);run(50);shot("4_recent");tap(180,242);want("side:2 ");run(20);shot("4b_side");tap(120,290);run(40);
 ui_card("04:A2:3B:91","MIFARE Ultralight","");run(40);
 scene("the letters");tap(120,230);run(40);tap(120,230);run(10);swipe(120,180,180-3*38,19,12);run(40);shot("5_name");tap(120,230);run(20);swipe(120,190,110,5);run(110);tap(120,230);tap(38,290);run(20);tap(206,230);run(20);tap(120,230);run(20);shot("5b_name");
 tap(190,290);run(40);scene("choosing a PIN");tap(44,140);tap(120,180);tap(120,257);run(3);shot("6_pin");tap(200,218);{string s=calls;if(s.rfind("create:AD",0)!=0||s.substr(s.size()-6)!=":1509 "){bad++;printf("BAD create [%s]\n",s.c_str());}else printf("(%s) ",s.c_str());calls.clear();}
 run(70);scene("sign out");tap(120,290);want("out ");run(60);
 ui_card("04:A2:3B:91:5C:12:80","MIFARE Ultralight","PLAYER");scene("a wrong PIN");run(40);tap(44,140);tap(44,140);tap(44,140);tap(44,140);run(30);want("pin:1111 ");shot("7_wrong");
 scene("the right one");tap(44,140);tap(120,180);tap(120,257);tap(200,218);want("pin:1509 ");run(8);shot("8a_session");run(150);shot("8_session");
 scene("options, coming in");tap(120,230);run(50);shot("9_options");scene("options, wheel");swipe(120,180,100,20,0);run(60);swipe(120,170,80,5);run(90);swipe(120,60,170,6);run(120);shot("9b_options");
 calls.clear();scene("options, a value");tap(206,230);run(5);shot("9c_value");run(30);tap(34,230);run(30);printf("(%s) ",calls.c_str());calls.clear();tap(120,290);want("done ");run(60);tap(120,230);run(50);calls.clear();
 scene("a finger on the heading");for(int i=0;i<70;i++){ui_touch(true,100,10);frame();}ui_touch(false,100,10);run(30);shot("a_held");tap(120,290);run(120);shot("b_again");scene(nullptr);
#define BAD_PAGE(n,why) if(ui_page()!=n){bad++;printf("BAD: %s, on %d\n",why,ui_page());}
 auto pull=[](int a,int b,int y,int n){for(int i=0;i<=n;i++){ui_touch(true,a+(b-a)*i/n,y+i*30/n);frame();}ui_touch(false,b,y+30);frame();run(8);};
 auto last=[]{string c=calls.substr(calls.rfind("cover:"));calls.clear();return c;};auto like=[&](const char*w){string c=last();if(c.rfind(w,0)!=0){bad++;printf("BAD: [%s], not [%s]\n",c.c_str(),w);}};
 auto cover=[]{tap(120,230);run(40);swipe(120,180,116,30,10);run(50);tap(120,230);run(50);BAD_PAGE(8,"not the cover")calls.clear();};
 scene("a song's bars");lifts=true;ui_session("PLAYER",128,"");run(40);calls.clear();BAD_PAGE(5,"not the session"){const UiCover two[]={{1,2,30},{0,3,20}};ui_cover(two,0,0);}
 ui_song(true,"my song");ui_green(607);run(60);shot("e_song");BAD_PAGE(7,"not the song's")tap(60,69);run(8);want("cover:0:2:30/0:3:20 ");shot("e_off");tap(60,69);run(8);want("cover:1:2:30/0:3:20 ");tap(204,69);run(8);want("cover:1:3:30/0:3:20 ");
 pull(40,130,60,15);shot("e_pulled");like("cover:1:3:7");pull(130,60,130,15);like("cover:1:3:7");shot("e_lift");pull(60,170,130,15);like("cover:1:3:3");shot("e_pushed");tap(204,139);run(8);like("cover:1:3:3");
 pull(200,110,200,15);{string c=last();if(c.find("~45 ")==string::npos&&c.find("~50 ")==string::npos){bad++;printf("BAD: the combo %s\n",c.c_str());}}shot("e_combo");tap(60,209);run(8);if(last().find("~100 ")==string::npos)bad++;tap(60,209);run(8);{string c=last();if(c.find("~45 ")==string::npos&&c.find("~50 ")==string::npos){bad++;printf("BAD: the combo back %s\n",c.c_str());}}
 pull(220,10,200,15);if(last().find("~100 ")==string::npos)bad++;tap(60,209);run(8);{string c=last();if(c.find("~45 ")==string::npos&&c.find("~50 ")==string::npos){bad++;printf("BAD: pulled away, back %s\n",c.c_str());}}
 tap(120,280);run(8);if(last().find("^100 ")==string::npos)bad++;shot("e_judge");tap(120,280);run(8);if(last().find("^")!=string::npos)bad++;tap(120,15);run(8);want("");
 for(int i=0;i<9;i++){ui_touch(true,60,70);frame();}ui_song(false,nullptr);frame();ui_touch(false,60,70);run(40);want("");BAD_PAGE(5,"after the song")ui_song(true,nullptr);run(20);BAD_PAGE(5,"came back by itself")ui_song(false,nullptr);
 tap(120,230);run(40);ui_song(true,"other");want("done ");run(40);BAD_PAGE(7,"options stayed")ui_signed_out();run(20);BAD_PAGE(7,"signed out")ui_card("04:A2:3B:91","MIFARE Ultralight","PLAYER");run(40);shot("e_card");tap(120,297);want("cancel ");run(40);BAD_PAGE(7,"no way back to the song's")ui_song(false,nullptr);run(40);BAD_PAGE(0,"end")lifts=false;scene(nullptr);
 scene("lane cover, in a song");ui_card("04:A2:3B:91","MIFARE Ultralight","PLAYER");run(30);ui_session("PLAYER",128,"");run(60);calls.clear();{const UiCover two[]={{1,2,30},{0,3,20}};ui_cover(two,0,0);}
 cover();ui_green(607);if(ui_page()!=8){bad++;printf("BAD: not the cover, %d\n",ui_page());}shot("f_cover");
 tap(84,290);run(6);want("cover:1:2:31 ");tap(32,290);run(6);want("cover:1:2:30 ");tap(206,230);run(3);shot("f_slide");run(30);want("cover:1:3:30 ");for(int k=4;k<9;k++){tap(206,230);run(30);shot(("f_c"+to_string(k%8)).c_str());}calls.clear();
 tap(34,230);run(20);want("cover:1:7:30 ");tap(84,290,70);run(10);printf("(%s) ",calls.c_str());calls.clear();shot("f_low");swipe(120,90,120,5);run(6);calls.clear();swipe(120,100,190,20);swipe(120,150,60,20);run(10);printf("(%s) ",calls.c_str());calls.clear();shot("f_pulled");
 swipe(120,80,195,6);swipe(120,80,195,6);run(10);if(calls.find(":90 ")==string::npos){bad++;printf("BAD: not at the end [%s]\n",calls.c_str());}calls.clear();tap(142,290);run(10);want("cover:0:7:90 ");shot("f_hidden");
 tap(204,290);run(40);BAD_PAGE(6,"back")tap(120,290);run(40);if(ui_page()!=5)bad++;
 scene("the lift too");lifts=true;cover();{const UiCover two[]={{1,2,30},{0,3,20}};ui_cover(two,0,0);}tap(91,53);run(30);shot("g_lift0");tap(142,290);run(10);want("cover:1:2:30/1:3:20 ");shot("g_both");
 tap(32,290);run(8);want("cover:1:2:30/1:3:21 ");tap(84,290);run(8);want("cover:1:2:30/1:3:20 ");tap(206,230);run(3);shot("g_slide");run(20);want("cover:1:2:30/1:4:20 ");swipe(120,175,82,30);run(10);if(calls.find("cover:1:2:5/1:4:85 ")==string::npos&&calls.find("/1:4:")==string::npos){bad++;printf("BAD: the lift [%s]\n",calls.c_str());}printf("(%s) ",calls.substr(calls.size()>60?calls.size()-60:0).c_str());calls.clear();shot("g_pushed");
 {const UiCover two[]={{1,1,25},{1,6,35}};ui_cover(two,0,0);}run(10);swipe(120,80,90,6);run(8);shot("g_pull");if(calls.find("cover:1:1:3")==string::npos){bad++;printf("BAD: the cover under the finger [%s]\n",calls.c_str());}calls.clear();tap(204,290);run(40);tap(120,290);run(40);{const UiCover two[]={{0,7,90},{0,3,20}};ui_cover(two,0,0);}lifts=false;
 scene("the combo");cover();{const UiCover two[]={{0,2,30},{0,3,20}};ui_cover(two,0,0);}run(5);tap(148,53);run(30);shot("i_full");tap(34,230);run(8);want("cover:0:2:30~5 ");tap(34,230,60);run(10);if(calls.find("~40 ")==string::npos){bad++;printf("BAD: held [%s]\n",calls.c_str());}shot("i_held");calls.clear();tap(120,245);run(8);want("cover:0:2:30~50 ");shot("i_half");tap(60,290);run(8);want("cover:0:2:30~100 ");shot("i_hidden");tap(60,290);run(8);want("cover:0:2:30~50 ");tap(206,230);run(8);want("cover:0:2:30~45 ");tap(44,53);run(20);shot("i_cover");tap(142,290);run(8);want("cover:1:2:30~45 ");tap(148,53);run(20);shot("i_both");tap(205,53);run(20);shot("i_judge");tap(34,230);run(8);want("cover:1:2:30~45^5 ");tap(120,245);run(8);want("cover:1:2:30~45^50 ");shot("i_jhalf");tap(60,290);run(8);want("cover:1:2:30~45^100 ");shot("i_jhidden");tap(60,290);run(8);want("cover:1:2:30~45^50 ");tap(148,53);run(20);tap(206,230);run(8);want("cover:1:2:30~40^50 ");tap(178,290);run(40);BAD_PAGE(6,"back")tap(120,290);run(40);calls.clear(); scene("no touch");calls.clear();ui_signed_out();run(60);ui_trouble("TOUCH NOT WORKING");run(20);shot("h_card");ui_card("04:A2","MIFARE","PLAYER");run(60);shot("h_pin");run(3480);if(calls.find("cancel")!=string::npos){bad++;printf("BAD: too soon\n");}run(120);shot("h_back");if(calls.find("cancel")==string::npos){bad++;printf("BAD: the PIN page stays [%s]\n",calls.c_str());}ui_trouble("");ui_card("04:A2","MIFARE","PLAYER");run(40);tap(120,297);run(30);ui_session("PLAYER",12,"");{const UiCover two[]={{0,7,90},{0,3,20}};ui_cover(two,0,0);}run(60);calls.clear(); scene("lane cover, the options");tap(120,230);run(40);swipe(120,180,116,30,10);run(50);shot("f_row");tap(120,230);run(50);if(ui_page()!=8){bad++;printf("BAD: the row does not open it, %d\n",ui_page());}tap(142,290);run(10);want("cover:1:7:90 ");tap(204,290);run(40);shot("f_row2");if(ui_page()!=6){bad++;printf("BAD: back to %d\n",ui_page());}
 tap(120,230);run(40);BAD_PAGE(8,"the cover")ui_song(true,"other");want("done ");run(30);BAD_PAGE(7,"the song")ui_signed_out();run(20);BAD_PAGE(7,"the song")ui_song(false,nullptr);run(40);BAD_PAGE(0,"nobody is in")scene(nullptr);
 scene("the rank");ui_signed_out();run(30);ui_song(false,nullptr);ui_card("04:A2:3B:91","MIFARE Ultralight","PLAYER");run(30);ui_session("PLAYER",128,"my song  812400  #2");run(60);calls.clear();
 nrow=43;nhot=25;ui_rank({"StreetMix",43217,5,27,5923,0,0,0});run(40);shot("j_signin");want("");ui_rank({"StreetMix",43217,5,27,5923,0,43,25});tap(178,234);run(90);if(ui_page()!=9){bad++;printf("BAD: not the rank, %d\n",ui_page());}shot("j_rank");
 want("rank:0 rank:4 rank:8 rank:12 rank:16 rank:20 rank:24 rank:28 rank:32 rank:36 rank:40 ");tap(92,290);run(4);shot("j_turn");run(30);for(int k=0;k<6;k++){tap(92,290);run(20);}shot("j_last");tap(178,112);run(30);shot("j_other");for(int k=0;k<6;k++){tap(92,290);run(20);}shot("j_otherlast");tap(34,290);tap(62,112);run(30);want("");
 tap(178,290);run(40);if(ui_page()!=5)bad++;ui_song(true,"my song");run(30);ui_song(false,nullptr);ui_rank({"StreetMix",43450,5,29,5690,233,43,25});run(50);shot("j_plus");ui_song(true,"my song");run(30);ui_song(false,nullptr);ui_rank({"StreetMix",49140,6,0,8190,5690,43,25});run(50);shot("j_up");
 ranked=false;calls.clear();tap(178,234);run(130);shot("j_waiting");want("rank:0 rank:0 rank:0 ");ranked=true;run(80);ui_song(true,"my song");run(30);if(ui_page()!=7)bad++;ui_song(false,nullptr);run(30);
 for(int k=0;k<11;k++){ui_rank({"5KeyMix",3000+k*650,k,k==10?100:40,k==10?0:512,0,3,0});run(3);if(!k){tap(178,234);}run(50);shot(("j_c"+to_string(k)).c_str());}nrow=3;nhot=1;ui_rank({"5KeyMix",0,0,0,7920,0,0,0});run(40);shot("j_none");tap(178,290);run(40);
 ui_signed_out();run(40);ui_card("04:A2:3B:92","MIFARE Ultralight","SOMEBODY");run(30);ui_session("SOMEBODY",1,"");run(60);shot("j_nobody");
 printf(bad?"%d BAD\n":"all good, %d pictures\n",bad?bad:frames);if(film)fclose(film);return bad!=0;}
