/* The selected spatial-gradient view. Total and load-difference quantities are
 * rendered independently at their own scales, then visually crossfaded. */
static const char *cloud_vs=
"#version 330\n"
"out vec2 uv;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);uv=p;gl_Position=vec4(p*2.0-1.0,0,1);}";
static const char *cloud_fs=
"#version 330\n"
"in vec2 uv;out vec4 finalColor;uniform sampler3D fieldVolume;uniform vec3 eye,forward,right,up,low,high;uniform float aspect,tanFov,logSpan,gradientTop,deltaTop,loadBlend;\n"
"vec3 rainbow(float h){return clamp(abs(mod(h*6.0+vec3(0,4,2),6.0)-3.0)-1.0,0.0,1.0)*.88+.12;}\n"
"vec4 gradientColor(float g,float top,float ds){float level=log(max(g/top,1e-25))/log(10.0);float slope=clamp(1.0+level/logSpan,0.0,1.0);float contour=.62+.38*cos(level*12.5663706);vec3 tint=rainbow(fract(level*.48+.62))*(.58+.42*contour);return vec4(tint,1.0-exp(-350.0*pow(slope,3.5)*ds));}\n"
"void main(){vec2 xy=uv*2.0-1.0;vec3 ray=normalize(forward+right*xy.x*aspect*tanFov+up*xy.y*tanFov);vec3 inv=1.0/ray;vec3 ta=(low-eye)*inv,tb=(high-eye)*inv,tn=min(ta,tb),tf=max(ta,tb);\n"
"float first=max(max(tn.x,tn.y),tn.z),last=min(min(tf.x,tf.y),tf.z);first=max(first,0.0);if(last<=first)discard;vec3 c0=vec3(0),c1=vec3(0);float a0=0,a1=0,ds=.00072;\n"
"for(int i=0;i<230;i++){float t=first+(float(i)+.5)*ds;if(t>last)break;vec3 p=eye+ray*t;vec3 uvw=(.5+(p-low)/(high-low)*vec3(39,39,35))/vec3(40,40,36);vec4 s=texture(fieldVolume,uvw);\n"
"if(loadBlend<1.0&&s.r>1e-25&&a0<.97){vec4 v=gradientColor(s.b,gradientTop,ds);c0+=(1.0-a0)*v.a*v.rgb;a0+=(1.0-a0)*v.a;}\n"
"if(loadBlend>0.0&&s.g>1e-25&&a1<.97){vec4 v=gradientColor(s.a,deltaTop,ds);c1+=(1.0-a1)*v.a*v.rgb;a1+=(1.0-a1)*v.a;}}\n"
"float a=mix(a0,a1,loadBlend);if(a<.0001)discard;finalColor=vec4(mix(c0,c1,loadBlend)/a,a);}";

/* ---- the precomputed field (rfid_bake.h) -------------------------------------
 * The same picture from stored data. A volume holds one byte a voxel: the
 * log10 level of the gradient. Each step is one volume fetch and one fetch from
 * a lookup texture that already holds the colour and opacity of that level for
 * a step of that length, premultiplied; no logarithm, power, exponential or
 * cosine runs per step. The output is premultiplied colour and opacity, so the
 * pass can render into a smaller target and be blended over the scene later.
 *
 * Step length may follow the level just read (lookup rows hold one, two and four
 * step lengths): the faint outer cloud changes slowly along a ray and its
 * opacity per step is tiny, so it is integrated in longer pieces.
 *
 * DUAL marches both views at once (they are both visible only while the view
 * crossfades). LEGACY reads a float gradient and evaluates the original
 * formulas per step: the comparison path for --encoding legacy bakes. */
static const char *baked_fs_head="#version 330\n";
static const char *baked_fs_body=
"#ifdef LOD0\n#define SAMPLE(s,p) textureLod(s,p,0.0)\n#else\n#define SAMPLE(s,p) texture(s,p)\n#endif\n"
"in vec2 uv;out vec4 finalColor;uniform sampler3D volumeA,volumeB;uniform sampler2D levelLut;\n"
"uniform vec3 eye,forward,right,up,marchLow,marchHigh,texScale,texBias;uniform float aspect,tanFov,stepLength,adaptive;uniform vec4 levelMap;uniform vec2 weight,stepBands;\n"
"#ifdef LEGACY\n"
"vec3 rainbow(float h){return clamp(abs(mod(h*6.0+vec3(0,4,2),6.0)-3.0)-1.0,0.0,1.0)*.88+.12;}\n"
"vec4 shade(float g,vec2 map,float k,float ds,out float u){float level=log(max(g*map.x,1e-25))/log(10.0);float slope=clamp(1.0+level/3.0,0.0,1.0);float contour=.62+.38*cos(level*12.5663706);\n"
"vec3 tint=rainbow(fract(level*.48+.62))*(.58+.42*contour);float a=1.0-exp(-350.0*pow(slope,3.5)*ds);u=1.0;return vec4(tint*a,a);}\n"
"#else\n"
"vec4 shade(float code,vec2 map,float k,float ds,out float u){u=code*map.x+map.y;return SAMPLE(levelLut,vec2(u,(k+.5)/3.0));}\n"
"#endif\n"
"void main(){vec2 xy=uv*2.0-1.0;vec3 ray=normalize(forward+right*xy.x*aspect*tanFov+up*xy.y*tanFov);vec3 inv=1.0/ray;vec3 ta=(marchLow-eye)*inv,tb=(marchHigh-eye)*inv,tn=min(ta,tb),tf=max(ta,tb);\n"
"float first=max(max(max(tn.x,tn.y),tn.z),0.0),span=min(min(tf.x,tf.y),tf.z)-first;vec4 sumA=vec4(0.0),sumB=vec4(0.0);\n"
"if(span>0.0){vec3 origin=(eye+ray*first)*texScale+texBias,along=ray*texScale;float s=0.0,k=0.0;\n"
/* PIPELINE (rfid.cloud_pipeline): the same steps in the same order, but the
 * volume sample of the next step is fetched before the lookup of this one, so
 * the two fetches of a step no longer wait on each other. The next position
 * depends only on this step's level (u), never on the lookup. */
"#if defined(PIPELINE)&&!defined(LEGACY)\n"
"float len=stepLength,centre=.5*len;\n"
"if(centre<=span){vec3 at=origin+along*centre;float codeA=SAMPLE(volumeA,at).r;\n"
"#ifdef DUAL\n"
"float codeB=SAMPLE(volumeB,at).r;\n"
"#endif\n"
"for(int i=0;i<230;i++){\n"
"#ifdef DUAL\n"
"bool doA=sumA.a<.97,doB=sumB.a<.97;float u=doA?codeA*levelMap.x+levelMap.y:-1.0,u2=doB?codeB*levelMap.z+levelMap.w:-1.0,uk=max(u,u2);\n"
"#else\n"
"float u=codeA*levelMap.x+levelMap.y,uk=u;\n"
"#endif\n"
"float kn=adaptive*(step(uk,stepBands.x)+step(uk,stepBands.y)),sn=s+len,lenn=stepLength*(1.0+kn*(.5+.5*kn)),centren=sn+.5*lenn;vec3 atn=origin+along*centren;\n"
"float codeAn=SAMPLE(volumeA,atn).r;\n"
"#ifdef DUAL\n"
"float codeBn=SAMPLE(volumeB,atn).r;\n"
"if(doA){vec4 v=SAMPLE(levelLut,vec2(u,(k+.5)/3.0));sumA+=(1.0-sumA.a)*v;}\n"
"if(doB){vec4 v=SAMPLE(levelLut,vec2(u2,(k+.5)/3.0));sumB+=(1.0-sumB.a)*v;}\n"
"if((sumA.a>=.97&&sumB.a>=.97)||centren>span)break;codeB=codeBn;\n"
"#else\n"
"vec4 v=SAMPLE(levelLut,vec2(u,(k+.5)/3.0));sumA+=(1.0-sumA.a)*v;if(sumA.a>=.97||centren>span)break;\n"
"#endif\n"
"s=sn;k=kn;len=lenn;codeA=codeAn;}}}\n"
"#else\n"
"for(int i=0;i<230;i++){float len=stepLength*(1.0+k*(.5+.5*k)),centre=s+.5*len;if(centre>span)break;vec3 at=origin+along*centre;float u,u2;\n"
"#ifdef DUAL\n"
"u=-1.0;u2=-1.0;if(sumA.a<.97){vec4 v=shade(SAMPLE(volumeA,at).r,levelMap.xy,k,len,u);sumA+=(1.0-sumA.a)*v;}\n"
"if(sumB.a<.97){vec4 v=shade(SAMPLE(volumeB,at).r,levelMap.zw,k,len,u2);sumB+=(1.0-sumB.a)*v;}\n"
"if(sumA.a>=.97&&sumB.a>=.97)break;u=max(u,u2);\n"
"#else\n"
"vec4 v=shade(SAMPLE(volumeA,at).r,levelMap.xy,k,len,u);sumA+=(1.0-sumA.a)*v;if(sumA.a>=.97)break;\n"
"#endif\n"
"s+=len;k=adaptive*(step(u,stepBands.x)+step(u,stepBands.y));}}\n"
"#endif\n"
"finalColor=sumA*weight.x+sumB*weight.y;}";
/* The reduced-resolution cloud image, stretched over the 3D viewport. */
static const char *composite_fs=
"#version 330\n"
"in vec2 uv;out vec4 finalColor;uniform sampler2D cloudImage;uniform vec4 region;\n"
"void main(){finalColor=texture(cloudImage,clamp(uv*region.xy,region.zw,region.xy-region.zw));}";
