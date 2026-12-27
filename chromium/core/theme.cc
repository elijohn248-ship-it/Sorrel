#include "core/theme.h"
#include "core/model.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace birch::core { namespace {
double Clamp(double x,double a=0,double b=1){return std::max(a,std::min(b,x));}
double Decode(double x){return x<=.04045?x/12.92:std::pow((x+.055)/1.055,2.4);}
double Encode(double x){x=Clamp(x);return x<=.0031308?12.92*x:1.055*std::pow(x,1/2.4)-.055;}
Lab Mix(Lab x,Lab y,double t){return {x.L+(y.L-x.L)*t,x.a+(y.a-x.a)*t,x.b+(y.b-x.b)*t};}
Lab Base(bool dark){return dark?ToOKLab({.12,.12,.14}):Lab{1,0,0};}
}
std::optional<RGB> ParseHex(const std::string& input){std::string s=input;auto b=s.find_first_not_of(" \t\r\n"),e=s.find_last_not_of(" \t\r\n");if(b==std::string::npos)return {};s=s.substr(b,e-b+1);if(!s.empty()&&s[0]=='#')s.erase(0,1);if(s.size()!=6)return {};unsigned v=0;std::istringstream in(s);in>>std::hex>>v;if(in.fail()||!in.eof())return {};return RGB{((v>>16)&255)/255.,((v>>8)&255)/255.,(v&255)/255.};}
std::string Hex(RGB c){return (std::string("#") + [&]{char b[7];std::snprintf(b,sizeof(b),"%02X%02X%02X",int(std::lround(Clamp(c.r)*255)),int(std::lround(Clamp(c.g)*255)),int(std::lround(Clamp(c.b)*255)));return std::string(b);}());}
Lab ToOKLab(RGB c){double r=Decode(c.r),g=Decode(c.g),b=Decode(c.b);double l=std::cbrt(.4122214708*r+.5363325363*g+.0514459929*b),m=std::cbrt(.2119034982*r+.6806995451*g+.1073969566*b),s=std::cbrt(.0883024619*r+.2817188376*g+.6299787005*b);return {.2104542553*l+.7936177850*m-.0040720468*s,1.9779984951*l-2.4285922050*m+.4505937099*s,.0259040371*l+.7827717662*m-.8086757660*s};}
RGB FromOKLab(Lab v){v.L=Clamp(v.L);auto calc=[](Lab q){double l=std::pow(q.L+.3963377774*q.a+.2158037573*q.b,3),m=std::pow(q.L-.1055613458*q.a-.0638541728*q.b,3),s=std::pow(q.L-.0894841775*q.a-1.2914855480*q.b,3);return RGB{4.0767416621*l-3.3077115913*m+.2309699292*s,-1.2684380046*l+2.6097574011*m-.3413193965*s,-.0041960863*l-.7034186147*m+1.7076147010*s};};RGB c=calc(v);for(int i=0;i<24&&(c.r<-.0005||c.g<-.0005||c.b<-.0005||c.r>1.0005||c.g>1.0005||c.b>1.0005);++i){v.a*=.92;v.b*=.92;c=calc(v);}return {Encode(c.r),Encode(c.g),Encode(c.b)};}
Lab Soften(RGB color,double intensity,bool dark,double brightness){Lab lab=ToOKLab(color),orig=lab;double c=std::hypot(lab.a,lab.b);if(c>.0001){double soft=.15*std::tanh(c/.15)*.9;lab.a*=soft/c;lab.b*=soft/c;}if(dark)lab.L=std::min(lab.L,.3+.2*lab.L);lab=Mix(lab,orig,Clamp(brightness));return Mix(Base(dark),lab,Clamp(intensity));}
double GrainAmount(const Theme&t){return Clamp(t.grain.value_or(.35));} double BrightnessAmount(const Theme&t){return Clamp(t.brightness.value_or(0));}
GrainTile GenerateGrainTile(){GrainTile tile;tile.rgba.resize(256*256*4);uint64_t seed=0x5EED50FFE1ULL;auto rand=[&](){seed=seed*6364136223846793005ULL+1442695040888963407ULL;return double(seed>>11)/double(1ULL<<53);};for(size_t i=0;i<256*256;++i){double n=(rand()+rand()+rand()+rand())/4-.5,v=Clamp(n*3.2,-1,1);auto alpha=static_cast<unsigned char>(std::abs(v)*255);auto shade=static_cast<unsigned char>(v>0?alpha:0);tile.rgba[i*4]=shade;tile.rgba[i*4+1]=shade;tile.rgba[i*4+2]=shade;tile.rgba[i*4+3]=alpha;}return tile;}
std::vector<Lab> SoftLabs(const Theme&t,bool dark){std::vector<Lab> out;for(auto&s:t.colors)if(auto c=ParseHex(s))out.push_back(Soften(*c,t.intensity,dark,BrightnessAmount(t)));if(out.empty())out.push_back(Base(dark));return out;}
std::array<RGB,16> GradientStops(const Theme&t,bool dark){auto labs=SoftLabs(t,dark);if(labs.size()==1){Lab a=labs[0],b=a;a.L=std::min(1.,a.L+.025);b.L=std::max(0.,b.L-.025);labs={a,b};}std::array<RGB,16> out;for(int k=0;k<16;++k){double u=double(k)/15*(labs.size()-1);size_t i=std::min(size_t(u),labs.size()-2);double f=u-i,e=.5*f+.5*f*f*(3-2*f);out[k]=FromOKLab(Mix(labs[i],labs[i+1],e));}return out;}

namespace {
// The colour at position t (0…1) along the stops.
RGB StopsAt(const std::array<RGB,16>& stops, double t) {
  const double position = Clamp(t) * 15;
  const int i = std::min(static_cast<int>(position), 14);
  const double f = position - i;
  const RGB& a = stops[static_cast<size_t>(i)];
  const RGB& b = stops[static_cast<size_t>(i) + 1];
  return {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
}
}  // namespace

RGB GradientAt(const std::array<RGB,16>& stops, double angle_degrees, double u, double v) {
  const double radians = angle_degrees * 3.14159265358979323846 / 180;
  const double c = std::cos(radians), s = std::sin(radians);
  // The start-to-end line has length 1, so the projection is the position.
  return StopsAt(stops, (u - (0.5 - c / 2)) * c + (v - (0.5 - s / 2)) * s);
}

void PaintBackdrop(const std::array<RGB,16>& stops, double angle_degrees, double grain_amount,
                   double window_w, double window_h, double scale,
                   int x0, int y0, int w, int h, std::vector<unsigned char>* rgba) {
  rgba->assign(static_cast<size_t>(std::max(0, w)) * static_cast<size_t>(std::max(0, h)) * 4, 255);
  if (w <= 0 || h <= 0 || window_w <= 0 || window_h <= 0 || scale <= 0) return;
  static const GrainTile tile = GenerateGrainTile();
  const double grain = Clamp(grain_amount) * 0.32;
  const bool grained = Clamp(grain_amount) > 0.001;
  const double radians = angle_degrees * 3.14159265358979323846 / 180;
  const double cs = std::cos(radians), sn = std::sin(radians);
  // t = (u - start_u)·cos + (v - start_v)·sin, linear in the device pixel.
  const double t0 = -(0.5 - cs / 2) * cs - (0.5 - sn / 2) * sn;
  for (int y = 0; y < h; ++y) {
    const double point_y = (y0 + y + 0.5) / scale;
    const double row_t = t0 + (1 - point_y / window_h) * sn;
    const size_t tile_y = static_cast<size_t>(std::floor(point_y * 2)) % 256;
    for (int x = 0; x < w; ++x) {
      const double point_x = (x0 + x + 0.5) / scale;
      RGB c = StopsAt(stops, row_t + point_x / window_w * cs);
      if (grained) {
        const size_t tile_x = static_cast<size_t>(std::floor(point_x * 2)) % 256;
        const unsigned char* g = &tile.rgba[(tile_y * 256 + tile_x) * 4];
        const double keep = 1 - g[3] / 255.0 * grain;
        const double add = g[0] / 255.0 * grain;  // premultiplied white or black
        c = {c.r * keep + add, c.g * keep + add, c.b * keep + add};
      }
      unsigned char* out = &(*rgba)[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4];
      out[0] = static_cast<unsigned char>(std::lround(Clamp(c.r) * 255));
      out[1] = static_cast<unsigned char>(std::lround(Clamp(c.g) * 255));
      out[2] = static_cast<unsigned char>(std::lround(Clamp(c.b) * 255));
      out[3] = 255;
    }
  }
}

void PaintCardLine(double card_x, double card_y, double card_w, double card_h, double radius,
                   double scale, int x0, int y0, int w, int h, std::vector<unsigned char>* rgba) {
  if (w <= 0 || h <= 0 || scale <= 0 || card_w <= 0 || card_h <= 0) return;
  if (rgba->size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return;
  const double r = std::max(0.0, std::min(radius, std::min(card_w, card_h) / 2));
  const double cx = card_x + card_w / 2, cy = card_y + card_h / 2;
  const double hx = card_w / 2 - r, hy = card_h / 2 - r;
  const double half = 0.5 / scale;  // half a device pixel, in points
  for (int y = 0; y < h; ++y) {
    const double py = (y0 + y + 0.5) / scale;
    for (int x = 0; x < w; ++x) {
      const double px = (x0 + x + 0.5) / scale;
      // Signed distance from the rounded rect's edge (outside > 0).
      const double qx = std::abs(px - cx) - hx, qy = std::abs(py - cy) - hy;
      const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0));
      const double d = outside + std::min(std::max(qx, qy), 0.0) - r;
      const double covered = std::min(d + half, kCardLineWidth) - std::max(d - half, 0.0);
      if (covered <= 0) continue;
      const double keep = 1 - kCardLineAlpha * std::min(1.0, covered / (2 * half));
      unsigned char* out = &(*rgba)[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4];
      for (int i = 0; i < 3; ++i) out[i] = static_cast<unsigned char>(std::lround(out[i] * keep));
    }
  }
}

void PaintFloatShadow(double box_x, double box_y, double box_w, double box_h, double scale,
                      int x0, int y0, int w, int h, std::vector<unsigned char>* rgba) {
  rgba->assign(static_cast<size_t>(std::max(0, w)) * static_cast<size_t>(std::max(0, h)) * 4, 0);
  if (w <= 0 || h <= 0 || scale <= 0 || box_w <= 0 || box_h <= 0) return;
  const double sigma = kFloatShadowBlur / 2;
  auto phi = [sigma](double d) { return 0.5 * (1 + std::erf(d / (sigma * std::sqrt(2.0)))); };
  const double top = box_y + kFloatShadowOffsetY, bottom = top + box_h;
  std::vector<double> across(static_cast<size_t>(w));
  for (int x = 0; x < w; ++x) {
    const double px = (x0 + x + 0.5) / scale;
    across[static_cast<size_t>(x)] = phi(px - box_x) - phi(px - (box_x + box_w));
  }
  for (int y = 0; y < h; ++y) {
    const double py = (y0 + y + 0.5) / scale;
    const double down = phi(py - top) - phi(py - bottom);
    for (int x = 0; x < w; ++x) {
      const double a = kFloatShadowAlpha * down * across[static_cast<size_t>(x)];
      (*rgba)[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4 + 3] =
          static_cast<unsigned char>(std::lround(std::clamp(a, 0.0, 1.0) * 255));
    }
  }
}
bool ThemeIsDark(bool is_private, std::vector<std::string> stops, const std::string& surround) {
  if (is_private) return true;
  if (stops.empty()) stops.push_back(surround);
  double sum = 0;
  int n = 0;
  for (const std::string& hex : stops) {
    if (hex.size() != 7 || hex[0] != '#') continue;
    unsigned v = 0;
    bool ok = true;
    for (size_t i = 1; i < 7; ++i) {
      const char c = hex[i];
      const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                  : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
      if (d < 0) ok = false;
      v = v * 16 + static_cast<unsigned>(d < 0 ? 0 : d);
    }
    if (!ok) continue;
    sum += (0.2126 * ((v >> 16) & 0xFF) + 0.7152 * ((v >> 8) & 0xFF) + 0.0722 * (v & 0xFF)) / 255.0;
    ++n;
  }
  return n > 0 && sum / n < 0.55;
}

}
