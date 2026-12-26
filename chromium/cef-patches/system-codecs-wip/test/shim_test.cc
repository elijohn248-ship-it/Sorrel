#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "media/system_codecs/backend.h"
using namespace media::system_codecs;
typedef std::vector<uint8_t> V;
static V rd(const char*p){std::ifstream f(p,std::ios::binary);return V(std::istreambuf_iterator<char>(f),{});}
static std::vector<V> aus(const V&b){std::vector<V> o;V c;bool vcl=false;std::vector<size_t> s;for(size_t i=0;i+3<b.size();++i)if(!b[i]&&!b[i+1]&&b[i+2]==1){s.push_back(i);i+=2;}s.push_back(b.size());
 for(size_t k=0;k+1<s.size();++k){int t=b[s[k]+3]&31;bool first=(t==1||t==5)&&(b[s[k]+4]&0x80);if(vcl&&(first||(t>=6&&t<=9))){o.push_back(c);c.clear();vcl=false;}c.push_back(0);c.insert(c.end(),b.begin()+s[k],b.begin()+s[k+1]);if(t==1||t==5)vcl=true;}if(!c.empty())o.push_back(c);return o;}
static std::vector<V> adts(const V&b){std::vector<V> o;size_t i=0;while(i+7<b.size()&&b[i]==0xff){size_t n=((b[i+3]&3)<<11)|(b[i+4]<<3)|(b[i+5]>>5);if(!n||i+n>b.size())break;o.emplace_back(b.begin()+i,b.begin()+i+n);i+=n;}return o;}
struct R{int frames=0,errors=0;uint64_t h=1469598103934665603ull;std::string info;bool order=true;double energy=0;};
static R run(Backend&be,CodecId id,const std::vector<V>&p,int flushAt=-1){Config c;c.codec=id;c.threads=3;c.sample_rate=44100;c.channels=2;R r;auto d=be.Create(c);if(!d){r.info="no decoder";return r;}
 int64_t last=-1;auto drain=[&]{for(;;){std::unique_ptr<Frame>f;auto x=d->Receive(&f);if(x==Result::kError){r.errors++;return;}if(x!=Result::kOk)return;r.frames++;if(id==CodecId::kH264&&f->pts_us<=last)r.order=false;last=f->pts_us;
  char t[200];if(id==CodecId::kH264){snprintf(t,200,"%dx%d fmt%d crop%d,%d col%d/%d/%d r%d sar%d:%d",f->width,f->height,(int)f->pixel_format,f->crop_right,f->crop_bottom,f->primaries,f->transfer,f->matrix,f->range,f->sar_num,f->sar_den);int bpp=(int)f->pixel_format>=4?2:1;for(int k=0;k<3;k++){int w=k&&((int)f->pixel_format!=3)?(f->width+1)/2:f->width,h=k&&((int)f->pixel_format==1||(int)f->pixel_format==4)?(f->height+1)/2:f->height;for(int y=0;y<h;y++)for(int x=0;x<w*bpp;x++){r.h^=f->planes[k][y*f->strides[k]+x];r.h*=1099511628211ull;}}}
  else{snprintf(t,200,"%dHz ch%d mask%llx n%d",f->sample_rate,f->channels,(unsigned long long)f->channel_mask,f->samples);for(int k=0;k<f->channels;k++){const float*s=(const float*)f->channel_data[k];for(int n=0;n<f->samples;n++)r.energy+=s[n]*s[n];}}r.info=t;}};
 int n=0;for(auto&a:p){if(n==flushAt){d->Flush();last=-1;}Result x=d->Send(a.data(),a.size(),n*40000);if(x==Result::kAgain){drain();x=d->Send(a.data(),a.size(),n*40000);}if(x==Result::kError)r.errors++;drain();n++;}
 d->Send(nullptr,0,0);drain();return r;}
int main(int c,char**v){BackendFactory f[]={CreateBackend58,CreateBackend59,CreateBackend60,CreateBackend61,CreateBackend62};int major=atoi(v[1]);
 void*u=dlopen(v[2],RTLD_NOW|RTLD_LOCAL),*a=u?dlopen(v[3],RTLD_NOW|RTLD_LOCAL):0;if(!a){printf("dlopen: %s\n",dlerror());return 2;}
 auto be=f[major-58](a,u);if(!be){printf("%d rejected\n",major);return 3;}printf("%d h264=%d aac=%d\n",major,be->Has(CodecId::kH264),be->Has(CodecId::kAac));
 for(int m=58;m<63;m++)if(m!=major&&f[m-58](a,u)){printf("WRONG VERSION ACCEPTED %d\n",m);return 4;}
 std::string D=v[4];for(const char*n:{"bear.h264","npot-video.h264","blackwhite_yuv444p-frame.h264"}){auto r=run(*be,CodecId::kH264,aus(rd((D+n).c_str())));printf("  %-30s frames=%d err=%d order=%d hash=%016llx %s\n",n,r.frames,r.errors,r.order,(unsigned long long)r.h,r.info.c_str());}
 std::vector<V> ten;for(int i=0;i<4;i++)ten.push_back(rd((D+"bear-320x180-10bit-frame-"+std::to_string(i)+".h264").c_str()));auto r=run(*be,CodecId::kH264,ten);printf("  %-30s frames=%d err=%d order=%d hash=%016llx %s\n","10bit",r.frames,r.errors,r.order,(unsigned long long)r.h,r.info.c_str());
 for(const char*n:{"bear.adts","bear-audio-implicit-he-aac-v2.aac","sfx.adts"}){auto r=run(*be,CodecId::kAac,adts(rd((D+n).c_str())));printf("  %-30s frames=%d err=%d energy=%.3f %s\n",n,r.frames,r.errors,r.energy,r.info.c_str());}
 V junk(5000);srand(7);for(auto&x:junk)x=rand();std::vector<V> bad=aus(rd((D+"bear.h264").c_str()));for(size_t i=3;i<bad.size();i+=5)for(size_t k=20;k<bad[i].size();k+=97)bad[i][k]^=0x5a;bad.push_back(junk);r=run(*be,CodecId::kH264,bad,10);printf("  damaged+flush: frames=%d err=%d (no crash)\n",r.frames,r.errors);}
