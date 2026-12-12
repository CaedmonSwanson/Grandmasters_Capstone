/* ---- MAX_EDGES by coverage (tree.detail = 2, tree.max_policy = 1) ------------------------
 * TREE_GEOMETRY.txt, "MAX EDGES". Included by tree_geometry.inc after tree_max_plan.
 *
 * MAX_EDGES lines are spread over the screen to light as many of the full picture's pixels as
 * they can, instead of being spent nearest the camera first (tree_max_plan, policy 0): where
 * lines pile onto pixels that are already lit (the far plies converging on the centre of the
 * view, a subtree seen edge-on, a zoomed-out overview) a sample of them shows the same picture;
 * where they are sparse (sister subtrees at the side of the view, the near plies) every one
 * counts. While everything in view fits MAX_EDGES, everything is drawn.
 *
 * Each frame the plan measures the density of the lines in view on a coarse screen grid (TILES
 * across): every chunk carries 8 sample lines (TreeBlock.rep, the first in its keep order: an
 * evenly spread subset), whose pixels go into the grid (a compact chunk's lines evenly over its
 * box on screen), giving each tile a density rho (line pixels per pixel). A line is kept with the
 * share
 *     s = min(1, L len^LENGTH w / rho~)  rho~: the density at the line's child end, 2^(bilinear of
 *                                              the tiles' log2 rho)
 *                                        len:  its length on screen, from its child end alone (one
 *                                              ply's step there plus two of its territory's sides)
 *                                        w:    2^(-FAR_DECAY (ply - camera ply - FAR_PLIES)) past
 *                                              FAR_PLIES plies ahead of the camera (off: 1)
 * by its place in its chunk's keep-rank order (MAX_EDGES chunks store it over the rank, keyed 2:
 * place < s keeps exactly the share s of a chunk, an evenly spread subset of every family and
 * corner), fading over BAND of s around it. L, the water level, is set so that the lines kept
 * number MAX_EDGES: every tile is drawn to the same density where it has that much, in full where
 * it has less, longer lines first (diminishing returns where lines overlap). Kept lines stand for
 * the ones dropped: their opacity a becomes 1 - (1 - a)^g, g = min(GLOW, 1/s).
 * Both ends of a line decide from its child end by the same expression (the parent end reads its
 * child's position as "the next vertex", TREE_NEXT_ATTRIB), and a dropped line leaves the clip
 * volume at both ends: nothing is rasterized for it. The shader reads log2(L / rho) from a small
 * half-float texture (the share map, bilinear); the plan evaluates the same function at the
 * samples in view, solves for L from a histogram of them, and submits of each chunk (sorted by
 * keep rank) only the prefix its largest share can reach (its box's least density, or for a
 * chunk spread wide its samples', SPREAD_MARGIN octaves up). Principal-variation lines are never
 * thinned. FADE dims with distance over the child ends in view. A function of the camera pose,
 * the sliders and the geometry only. Render thread. */
#define TREE_COV_MAX_W 256
#define TREE_COV_MAX_H 160
#define TREE_COV_LEVELS 9          /* the min pyramid of the density map: up to 256x160 down to 1x1 */
#define TREE_COV_BINS 2048         /* log histogram of the samples' saturation levels (the solve for L) */
#define TREE_COV_MARGIN .08f       /* log2 added to a chunk's bound: the GPU's half floats and 8-bit filter weights */
typedef struct { bool on,union_skip; float band,glow,far_plies,far_decay,spread_margin,rep_margin,length;int tiles; } TreeCoverTuning;
typedef struct { float lines,points,logw,ld_min,g0,h0,g1,h1,lmax;int first,samples;bool everywhere,partial,spread; } TreeCoverItem;
/* lines, points: in view (estimated from the chunk's representatives); logw: log2 of its largest far-ply weight;
 * g0..h1: where its child ends can be on the share map (texel coordinates; everywhere: the box reaches behind
 * the eye); first, samples: its representatives in view (tree_cov_line_g, later tree_cov_sample); ld_min: the
 * least log2 density - logw its lines can see (its bound). */
typedef struct { float value,lines; } TreeCoverSample;   /* log2 of the level at which it saturates (log2 rho~ - log2 w), lines it stands for */
static TreeCoverItem *tree_cov_items;static int tree_cov_item_capacity;
static TreeCoverSample *tree_cov_sample;static long tree_cov_sample_count,tree_cov_sample_capacity;
static float *tree_cov_line_g;static long tree_cov_line_count,tree_cov_line_capacity; /* texel coordinates, log2 w and lines of each representative in view */
static int tree_cov_w=64,tree_cov_h=40;
static double tree_cov_mass[TREE_COV_MAX_W*TREE_COV_MAX_H];            /* line pixels per tile */
static double tree_cov_diff[(TREE_COV_MAX_W+1)*(TREE_COV_MAX_H+1)];    /* chunk boxes: their pixels per tile, as a 2D difference */
static float tree_cov_ld[TREE_COV_MAX_W*TREE_COV_MAX_H];               /* log2 of each tile's density (empty tiles: their neighbours') */
static float tree_cov_log[TREE_COV_MAX_W*TREE_COV_MAX_H];              /* the share map: log2(L / rho) per tile, uploaded */
static float tree_cov_pyramid[TREE_COV_LEVELS][TREE_COV_MAX_W*TREE_COV_MAX_H]; /* minima of tree_cov_ld, 2x2 per level */
static int tree_cov_pw[TREE_COV_LEVELS],tree_cov_ph[TREE_COV_LEVELS];
static double tree_cov_hist_lines[TREE_COV_BINS],tree_cov_hist_rate[TREE_COV_BINS];
static unsigned tree_cov_texture;static int tree_cov_texture_w,tree_cov_texture_h;
static TreeProgram tree_cov_lines,tree_cov_points;
static int tree_cov_shape_loc[2],tree_cov_skip_loc[2],tree_cov_under_loc[2];
/* This frame's presented depth and the union layer's gain (tree_cov_presented), for the union skip. */
static int tree_cov_presented_depth;static float tree_cov_union_alpha;static bool tree_cov_skipping;
static int tree_cov_programs_state;          /* 0 not tried, 1 ready, -1 refused: the distance cut is used */
static float tree_cov_half[2];                /* the target's half width and height, pixels (the shader's length) */
static struct { double level,thinned_tiles;float far_start; } tree_cov_last; /* the last plan, for the log and the uniforms */
/* The rule's knobs (config/quality.conf; the originals keep the distance cut, policy 0). */
static TreeCoverTuning tree_cov_tuning(void){
    TreeCoverTuning t;
    t.on=lab_quality("tree.max_policy",0)>=1;
    t.band=Clamp(lab_quality("tree.max_band",.3f),.02f,1);
    t.glow=Clamp(lab_quality("tree.max_glow",4),1,64);
    t.far_plies=lab_quality("tree.max_far_plies",0);   /* 0: no ply rule */
    t.far_decay=Clamp(lab_quality("tree.max_far_decay",1),0,8);
    t.tiles=(int)Clamp(lab_quality("tree.max_tiles",64),8,TREE_COV_MAX_W);
    /* A chunk whose box spans more than 1.5 texels of the map bounds its share by its representatives'
     * largest, raised this many octaves (capped by its box's): <0 always the box's. */
    t.spread_margin=lab_quality("tree.max_spread_margin",-1);
    t.rep_margin=lab_quality("tree.max_rep_margin",-1);  /* the same for every chunk: <0 off */
    /* LENGTH: a line's share grows as its length on screen to this power (0: not at all): a long line
     * lights more new pixels than a short one in the same place. Its length, from its child end alone (both
     * ends must decide alike): the step of one ply there, plus two of its territory's sides. */
    t.length=Clamp(lab_quality("tree.max_length",0),0,2);
    /* The union's copies of the presented depth's own lines are dropped (that line, drawn on top, takes
     * on their opacity): the budget goes to lines not drawn twice. */
    t.union_skip=lab_quality("tree.max_union_skip",0)>0;
    return t;
}
static const char *tree_cov_vs=
    "in vec3 vertexPosition;in vec4 vertexColor;layout(location=12) in vec4 vertexDetail;layout(location=13) in vec3 vertexNext;\n"
    "uniform mat4 mvp;uniform vec2 focusCenter;uniform vec2 focusScale;uniform float front;uniform float plySpacing;uniform float depthScale;\n"
    "uniform float detailGain;uniform float layerOpacity;uniform float revealLimit;uniform vec3 pointSize;uniform vec3 eyePosition;\n"
    "uniform vec4 detailBand;uniform vec4 maxExtra;uniform vec4 coverRule;uniform vec4 coverShape;uniform sampler2D coverMap;uniform int skipMask;uniform float underAlpha;\n"
    "flat out vec3 lineColor;out float lineAlpha;out float plyDepth;\n"
    "#ifndef POINT_PASS\nflat out float lineBack;\n#endif\n"
    TREE_BACK_GLSL
    "vec3 warp(vec3 v){v.xy=(v.xy-focusCenter)*focusScale;v.z=front+(v.z-front)*depthScale;return v;}\n"
    "void main(){vec3 p=warp(vertexPosition);vec4 clip=mvp*vec4(p,1.0);plyDepth=vertexPosition.z/plySpacing;\n"
    /* The line's child end, by one expression from the raw input at both ends (same bits, same decision). */
    "vec3 raw=(gl_VertexID&1)!=0?vertexPosition:vertexNext;vec4 cc=mvp*vec4(warp(raw),1.0);float childPly=floor(raw.z/plySpacing+.5);\n"
    "float rank=(vertexDetail.z+vertexDetail.w*256.0+.5)*(1.0/65536.0);\n"
    "float lq=cc.w>1e-6?textureLod(coverMap,clamp(cc.xy/cc.w*.5+.5,0.0,1.0),0.0).r:64.0;\n"
    "float lt=0.0;if(coverShape.x>0.0&&cc.w>1e-6){vec4 pc=mvp*vec4(warp(raw-vec3(0.0,0.0,plySpacing)),1.0);\n"
    "float zl=pc.w>1e-6?length((cc.xy/cc.w-pc.xy/pc.w)*coverShape.yz):0.0;lt=coverShape.x*log2(max(1.0,zl+2.0*exp2(vertexDetail.x*.125-32.0)*maxExtra.y/cc.w));}\n"
    "float s=vertexDetail.x>254.5?1.0:exp2(min(0.0,lq+lt-coverRule.w*max(0.0,childPly-coverRule.z)));\n"
    "float bw=coverRule.x*s*min(1.0,2.0*(1.0-s));float keep=bw>0.0?clamp((s-rank)/bw+.5,0.0,1.0):(rank<s?1.0:0.0);\n"
    "float glow=min(coverRule.y,1.0/max(s,1e-6));float fog=1.0/(1.0+detailBand.z*max(0.0,distance(p,eyePosition)-detailBand.w));\n"
    "#ifdef POINT_PASS\n"
    "float size=clamp(pointSize.x/clip.w,pointSize.y,pointSize.z);\n"
    "if(maxExtra.x>0.0&&vertexDetail.x<254.5){size=min(size,maxExtra.x*exp2(vertexDetail.x*.125-32.0)*maxExtra.y/max(clip.w,1e-6));\n"
    "if(size<1.0){float cover=size*size;keep*=clamp((cover-rank)/cover+.5,0.0,1.0);}}\n"
    "bool hidden=childPly>=revealLimit||keep<=0.0||(int(vertexDetail.y+.5)&skipMask)!=0;\n"
    "lineAlpha=(1.0-pow(1.0-min(.95,vertexColor.a*detailGain*5.0)*fog*layerOpacity,glow))*keep*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0);\n"
    "gl_PointSize=max(size,1.0);\n"
    "#else\n"
    "bool hidden=childPly-1.0>=revealLimit||keep<=0.0||(int(vertexDetail.y+.5)&skipMask)!=0;\n"
    "float a=min(.8,vertexColor.a*detailGain)*fog*layerOpacity;a=1.0-(1.0-a)*(1.0-underAlpha*fog);\n"
    "lineAlpha=(1.0-pow(1.0-a,glow))*keep;\n"
    "lineBack=(gl_VertexID&1)==0?backFade(clip,cc,mvp[2]):0.0;\n" /* the parent end (the provoking vertex) measures the line */
    "#endif\n"
    "lineColor=vertexColor.rgb;gl_Position=hidden?vec4(2.0,2.0,2.0,1.0):clip;}";
/* The coverage lines' fragments: tree_fast_line_fs's, faded by lineBack (the parent end's backFade). */
static const char *tree_cov_line_fs=
    "#version 330\n"
    "flat in vec3 lineColor;in float lineAlpha;in float plyDepth;flat in float lineBack;uniform float revealLimit;out vec4 finalColor;\n"
    "void main(){finalColor=vec4(lineColor,lineAlpha*(1.0-lineBack)*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0));}";
static bool tree_cov_programs_ready(void){
    if(!tree_cov_programs_state){
        bool ok=tree_line_shader.id&&
                tree_program_load_with(&tree_cov_lines,false,tree_cov_vs,tree_cov_line_fs)&&tree_program_load_with(&tree_cov_points,true,tree_cov_vs,tree_fast_point_fs);
        if(ok){glGenTextures(1,&tree_cov_texture);ok=tree_cov_texture!=0;}
        if(ok){
            const TreeProgram *programs[2]={&tree_cov_lines,&tree_cov_points};
            for(int i=0;i<2;i++){tree_cov_shape_loc[i]=GetShaderLocation(programs[i]->shader,"coverShape");
                tree_cov_skip_loc[i]=GetShaderLocation(programs[i]->shader,"skipMask");tree_cov_under_loc[i]=GetShaderLocation(programs[i]->shader,"underAlpha");}
        }
        tree_cov_programs_state=ok?1:-1;
        if(!ok)printf("Tree: MAX_EDGES coverage shaders rejected by this driver; the distance cut is used.\n");
        fflush(stdout);
    }
    return tree_cov_programs_state>0;
}
/* The share map at the plan's grid size: half floats, filtered (bilinear between tile centres). */
static void tree_cov_upload(void){
    glBindTexture(GL_TEXTURE_2D,tree_cov_texture);
    if(tree_cov_texture_w!=tree_cov_w||tree_cov_texture_h!=tree_cov_h){
        glTexImage2D(GL_TEXTURE_2D,0,GL_R16F,tree_cov_w,tree_cov_h,0,GL_RED,GL_FLOAT,tree_cov_log);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        tree_cov_texture_w=tree_cov_w;tree_cov_texture_h=tree_cov_h;
    }else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,tree_cov_w,tree_cov_h,GL_RED,GL_FLOAT,tree_cov_log);
    glBindTexture(GL_TEXTURE_2D,0);
}
/* The share map's texel coordinates of a point (normalized device coordinates): the shader's
 * lookup, uv clamped to 0..1, texel centres at whole numbers. */
static float tree_cov_gx(float ndc){float u=Clamp(ndc*.5f+.5f,0,1);return u*tree_cov_w-.5f;}
static float tree_cov_gy(float ndc){float v=Clamp(ndc*.5f+.5f,0,1);return v*tree_cov_h-.5f;}
static int tree_cov_tile_x(float ndc){int t=(int)floorf((ndc*.5f+.5f)*tree_cov_w);return t<0?0:t>=tree_cov_w?tree_cov_w-1:t;}
static int tree_cov_tile_y(float ndc){int t=(int)floorf((ndc*.5f+.5f)*tree_cov_h);return t<0?0:t>=tree_cov_h?tree_cov_h-1:t;}
/* log2 of the density the shader sees at texel coordinates (g,h): bilinear in the tiles' log2 rho, clamped to the edge. */
static float tree_cov_bilinear(float g,float h){
    int i0=(int)floorf(g),j0=(int)floorf(h);float fx=g-i0,fy=h-j0;int i1=i0+1,j1=j0+1;
    i0=i0<0?0:i0>=tree_cov_w?tree_cov_w-1:i0;i1=i1<0?0:i1>=tree_cov_w?tree_cov_w-1:i1;
    j0=j0<0?0:j0>=tree_cov_h?tree_cov_h-1:j0;j1=j1<0?0:j1>=tree_cov_h?tree_cov_h-1:j1;
    const float *ld=tree_cov_ld;int w=tree_cov_w;
    return (ld[j0*w+i0]*(1-fx)+ld[j0*w+i1]*fx)*(1-fy)+(ld[j1*w+i0]*(1-fx)+ld[j1*w+i1]*fx)*fy;
}
/* The least log2 density the shader can see over texel coordinates g0..g1, h0..h1: a bilinear
 * function's minimum over a box lies on the box's corners, its edges' grid crossings or the grid
 * points inside; a large box takes the least tile it reaches (from the min pyramid). */
static float tree_cov_box_min(float g0,float h0,float g1,float h1){
    if(g1-g0<=6&&h1-h0<=6){
        float xs[10],ys[10];int nx=0,ny=0;xs[nx++]=g0;ys[ny++]=h0;
        for(float g=floorf(g0)+1;g<g1&&nx<9;g++)xs[nx++]=g;
        for(float h=floorf(h0)+1;h<h1&&ny<9;h++)ys[ny++]=h;
        xs[nx++]=g1;ys[ny++]=h1;
        float best=INFINITY;
        for(int a=0;a<nx;a++)for(int b=0;b<ny;b++)best=fminf(best,tree_cov_bilinear(xs[a],ys[b]));
        return best;
    }
    int x0=(int)floorf(g0),y0=(int)floorf(h0),x1=(int)ceilf(g1),y1=(int)ceilf(h1);
    x0=x0<0?0:x0;y0=y0<0?0:y0;x1=x1>=tree_cov_w?tree_cov_w-1:x1;y1=y1>=tree_cov_h?tree_cov_h-1:y1;
    int l=0;while(l<TREE_COV_LEVELS-1&&((x1>>l)-(x0>>l)>1||(y1>>l)-(y0>>l)>1))l++;
    float best=INFINITY;
    for(int y=y0>>l;y<=(y1>>l)&&y<tree_cov_ph[l];y++)for(int x=x0>>l;x<=(x1>>l)&&x<tree_cov_pw[l];x++)best=fminf(best,tree_cov_pyramid[l][y*tree_cov_pw[l]+x]);
    return best;
}
/* The part of the segment a-b (clip x,y,w) in front of the eye and inside a view of half_w x half_h
 * pixels each side of the centre, in pixels from the centre (tree_lod_line_pixels' clipping): false if none. */
static bool tree_cov_segment(float ax,float ay,float aw,float bx,float by,float bw,float half_w,float half_h,float out[4]){
    const float near=.01f;
    if(aw<near&&bw<near)return false;
    if(aw<near){float u=(near-aw)/(bw-aw);ax+=(bx-ax)*u;ay+=(by-ay)*u;aw=near;}
    else if(bw<near){float u=(near-bw)/(aw-bw);bx+=(ax-bx)*u;by+=(ay-by)*u;bw=near;}
    float x=ax/aw*half_w,y=ay/aw*half_h,dx=bx/bw*half_w-x,dy=by/bw*half_h-y,enter=0,leave=1;
    const float step[4]={-dx,dx,-dy,dy},room[4]={x+half_w,half_w-x,y+half_h,half_h-y};
    for(int side=0;side<4;side++){
        if(step[side]==0){if(room[side]<0)return false;continue;}
        float at=room[side]/step[side];
        if(step[side]<0){if(at>leave)return false;if(at>enter)enter=at;}
        else{if(at<enter)return false;if(at<leave)leave=at;}
    }
    out[0]=x+dx*enter;out[1]=y+dy*enter;out[2]=x+dx*leave;out[3]=y+dy*leave;return true;
}
/* The least and greatest squared distance from the eye to the part of the rectangle x0..x1 x y0..y1
 * (warped world) at depth z that lies inside the view volume: the rectangle clipped against the six
 * planes as a polygon (Sutherland-Hodgman), its corners' distances, and the foot of the eye on its
 * plane when that is inside. False when nothing of it is in view. */
static bool tree_cov_clipped_range(float x0,float y0,float x1,float y1,float z,Matrix m,Vector3 eye,double *near2,double *far2){
    float poly[2][12][3];int n=4,cur=0;
    const float xs[4]={x0,x1,x1,x0},ys[4]={y0,y0,y1,y1};
    for(int i=0;i<4;i++){poly[0][i][0]=xs[i];poly[0][i][1]=ys[i];poly[0][i][2]=z;}
    for(int plane=0;plane<6&&n>0;plane++){
        int out=0;const float (*in)[3]=poly[cur];float (*to)[3]=poly[cur^1];
        float d[12];
        for(int i=0;i<n;i++){
            float x=in[i][0],y=in[i][1],zz=in[i][2],cw=m.m3*x+m.m7*y+m.m11*zz+m.m15;
            float c=plane<2?m.m0*x+m.m4*y+m.m8*zz+m.m12:plane<4?m.m1*x+m.m5*y+m.m9*zz+m.m13:m.m2*x+m.m6*y+m.m10*zz+m.m14;
            d[i]=plane&1?cw-c:cw+c;
        }
        for(int i=0;i<n&&out<11;i++){
            int j=(i+1)%n;
            if(d[i]>=0){memcpy(to[out++],in[i],sizeof(float)*3);}
            if((d[i]>=0)!=(d[j]>=0)&&out<12){float u=d[i]/(d[i]-d[j]);for(int k2=0;k2<3;k2++)to[out][k2]=in[i][k2]+(in[j][k2]-in[i][k2])*u;out++;}
        }
        n=out;cur^=1;
    }
    if(n<=0)return false;
    double lo=INFINITY,hi=0;
    for(int i=0;i<n;i++){double dx=poly[cur][i][0]-eye.x,dy=poly[cur][i][1]-eye.y,dz=poly[cur][i][2]-eye.z,dd=dx*dx+dy*dy+dz*dz;lo=fmin(lo,dd);hi=fmax(hi,dd);}
    if(eye.x>=fminf(x0,x1)&&eye.x<=fmaxf(x0,x1)&&eye.y>=fminf(y0,y1)&&eye.y<=fmaxf(y0,y1)){
        float cw=m.m3*eye.x+m.m7*eye.y+m.m11*z+m.m15,cx=m.m0*eye.x+m.m4*eye.y+m.m8*z+m.m12,cy=m.m1*eye.x+m.m5*eye.y+m.m9*z+m.m13,cz=m.m2*eye.x+m.m6*eye.y+m.m10*z+m.m14;
        if(cw>0&&fabsf(cx)<=cw&&fabsf(cy)<=cw&&fabsf(cz)<=cw)lo=fmin(lo,(double)(z-eye.z)*(z-eye.z));
    }
    *near2=lo;*far2=hi;return true;
}
static bool tree_cov_grow(void **array,long *capacity,long need,size_t size){
    if(need<=*capacity)return true;
    long grown=*capacity?*capacity:1<<14;while(grown<need)grown*=2;
    void *more=realloc(*array,(size_t)grown*size);if(!more)return false;
    *array=more;*capacity=grown;return true;
}
/* Spread mass evenly over the rectangle x0..x1, y0..y1 of the grid (tile units, continuous), as a
 * 2D difference (tree_cov_diff): each axis is its whole tiles and the two partial ones, so the
 * splat moves continuously with the rectangle. */
static void tree_cov_splat_box(float x0,float y0,float x1,float y1,double mass){
    const int W=tree_cov_w,H=tree_cov_h;
    x0=Clamp(x0,0,W-1e-3f);x1=Clamp(x1,x0+1e-3f,(float)W);y0=Clamp(y0,0,H-1e-3f);y1=Clamp(y1,y0+1e-3f,(float)H);
    float sx[3][3],sy[3][3];int nx=0,ny=0; /* (first tile, last tile, weight) */
    for(int axis=0;axis<2;axis++){
        float a=axis?y0:x0,b=axis?y1:x1;float (*seg)[3]=axis?sy:sx;int *count=axis?&ny:&nx;
        int ia=(int)floorf(a),ib=(int)ceilf(b)-1;
        if(ia==ib){seg[(*count)++][0]=(float)ia;seg[*count-1][1]=(float)ia;seg[*count-1][2]=b-a;continue;}
        seg[*count][0]=seg[*count][1]=(float)ia;seg[(*count)++][2]=ia+1-a;
        if(ib-1>=ia+1){seg[*count][0]=(float)(ia+1);seg[*count][1]=(float)(ib-1);seg[(*count)++][2]=1;}
        seg[*count][0]=seg[*count][1]=(float)ib;seg[(*count)++][2]=b-ib;
    }
    double d=mass/((double)(x1-x0)*(y1-y0));
    for(int i=0;i<nx;i++)for(int j=0;j<ny;j++){
        int a=(int)sx[i][0],b=(int)sx[i][1],c=(int)sy[j][0],e=(int)sy[j][1];double v=d*sx[i][2]*sy[j][2];
        tree_cov_diff[c*(W+1)+a]+=v;tree_cov_diff[c*(W+1)+b+1]-=v;tree_cov_diff[(e+1)*(W+1)+a]-=v;tree_cov_diff[(e+1)*(W+1)+b+1]+=v;
    }
}
static void tree_cov_plan(const TreeTuning *q,const TreeCoverTuning *k,const TreeDraw *draws,int draw_count,TreeFocus f,Camera3D c,Matrix m,
                          float reveal_limit,float width,float height,float line_px,const TreeCull *cull,bool full,TreeDetailPlan *plan){
    memset(plan,0,sizeof(*plan));
    TreeMaxFrame *mf=&tree_max_frame;memset(mf,0,sizeof(*mf));
    float spacing=tree_ply_spacing(),ds=tree_depth_scale(f),half_w=width*.5f,half_h=height*.5f;Vector3 eye=c.position;
    tree_cov_half[0]=half_w;tree_cov_half[1]=half_h;tree_cov_w=k->tiles;tree_cov_h=(int)Clamp(roundf(k->tiles*height/fmaxf(width,1)),4,TREE_COV_MAX_H);
    const int W=tree_cov_w,H=tree_cov_h;
    double tile_area=(double)width*height/(W*H);float tile_px=sqrtf((float)tile_area);
    memset(tree_cov_mass,0,sizeof(double)*W*H);memset(tree_cov_diff,0,sizeof(double)*(W+1)*(H+1));
    float far_start=k->far_plies>0?f.ply+k->far_plies:1e9f,far_decay=k->far_plies>0?k->far_decay:0;
    float px_unit=height*.5f/tanf(c.fovy*DEG2RAD*.5f)*sqrtf(fabsf(f.scale.x*f.scale.y)),gamma=k->length;
    int n=0;double total=0,in_view=0,dlo=INFINITY,dhi=0;long exact=0;tree_cov_line_count=0;
    for(int i=0;i<draw_count&&i<16;i++){
        const TreeDraw *d=&draws[i];plan->first[i]=n;
        const TreeBlockSet *set=&tree_block_sets[d->context];
        if(d->gain<=0||d->opacity<=0||!set->ready||!set->chunked)continue;
        /* the union layer without the presented depth's own paths (tree.max_union_skip) */
        int skip_bit=d->context&&tree_cov_skipping&&tree_cov_presented_depth>=3&&tree_cov_presented_depth<=10?1<<(tree_cov_presented_depth-3):0;
        for(int iteration=d->first;iteration<=d->last&&iteration<65;iteration++)
        for(int gi=set->iteration_group_first[iteration];gi<set->iteration_group_first[iteration]+set->iteration_groups[iteration];gi++){
            const TreeChunkGroup *g=&set->groups[gi];
            total+=g->edges;
            if(g->z0>=reveal_limit*spacing)continue; /* the clock's reveal: only with tree.clock_limits */
            int view=cull->all?2:tree_box_test_z(g->x0,g->y0,g->x1,g->y1,g->z0,g->z1,cull);
            if(!view)continue;
            for(int j=g->first;j<g->first+g->count;j++){
                const TreeBlock *b=&set->blocks[j];
                int edges=b->edge_at[TREE_BLOCK_BINS],points=b->point_at[TREE_BLOCK_BINS];
                if(!edges&&!points)continue;
                int chunk_view=view==2?2:tree_box_test_z(b->x0,b->y0,b->x1,b->y1,b->z0,b->z1,cull);
                if(!chunk_view)continue;
                if(n>=tree_detail_item_capacity||n>=tree_cov_item_capacity){
                    int capacity=tree_detail_item_capacity>tree_cov_item_capacity?tree_detail_item_capacity:tree_cov_item_capacity;
                    capacity=capacity?capacity*2:4096;
                    TreeDetailItem *grown=realloc(tree_detail_items,(size_t)capacity*sizeof(*grown));
                    if(!grown)goto planned;
                    tree_detail_items=grown;tree_detail_item_capacity=capacity;
                    TreeCoverItem *more=realloc(tree_cov_items,(size_t)capacity*sizeof(*more));
                    if(!more)goto planned;
                    tree_cov_items=more;tree_cov_item_capacity=capacity;
                }
                /* the chunk's child plies: its level, or (the last level holds every deeper ply) from its z range */
                float child_lo=b->level<TREE_LOD_LEVELS-1?(float)b->level:fmaxf((float)b->level,floorf(b->z0/spacing+.5f)+1);
                TreeCoverItem ci={.logw=-far_decay*fmaxf(0,child_lo-far_start),.first=(int)tree_cov_line_count};
                /* Its box on screen at both depths (its lines' pixels) and at the child depth (where the shader looks
                 * their shares up), in tiles and texel coordinates. A box reaching behind the eye: anywhere. */
                float lo_x=INFINITY,lo_y=INFINITY,hi_x=-INFINITY,hi_y=-INFINITY,clo_x=INFINITY,clo_y=INFINITY,chi_x=-INFINITY,chi_y=-INFINITY;
                bool deep=b->level>=TREE_LOD_LEVELS-1;
                for(int corner=0;corner<8;corner++){
                    float x=((corner&1?b->x1:b->x0)-f.center.x)*f.scale.x,y=((corner&2?b->y1:b->y0)-f.center.y)*f.scale.y,z=f.front+((corner&4?b->z1:b->z0)-f.front)*ds;
                    float cw=m.m3*x+m.m7*y+m.m11*z+m.m15;
                    if(cw<=1e-4f){ci.everywhere=true;continue;}
                    float nx=(m.m0*x+m.m4*y+m.m8*z+m.m12)/cw,ny=(m.m1*x+m.m5*y+m.m9*z+m.m13)/cw;
                    lo_x=fminf(lo_x,nx);hi_x=fmaxf(hi_x,nx);lo_y=fminf(lo_y,ny);hi_y=fmaxf(hi_y,ny);
                    if(deep||(corner&4)){clo_x=fminf(clo_x,nx);chi_x=fmaxf(chi_x,nx);clo_y=fminf(clo_y,ny);chi_y=fmaxf(chi_y,ny);}
                }
                if(chunk_view==1){
                    /* FADE's range: the part of its box at the children's plies that is in view */
                    float pz1=b->z1,pz0=fminf(b->z1,fmaxf(b->z0+spacing,b->level*spacing));
                    float xa=(b->x0-f.center.x)*f.scale.x,xb=(b->x1-f.center.x)*f.scale.x,ya=(b->y0-f.center.y)*f.scale.y,yb=(b->y1-f.center.y)*f.scale.y;
                    for(int zi=0;zi<(pz1>pz0?2:1);zi++){
                        double lo2,hi2;float zz=f.front+((zi?pz0:pz1)-f.front)*ds;
                        if(tree_cov_clipped_range(xa,ya,xb,yb,zz,m,eye,&lo2,&hi2)){dlo=fmin(dlo,lo2);dhi=fmax(dhi,hi2);}
                    }
                }
                if(chunk_view==2){
                    /* FADE's range, as tree_max_plan takes it: the child ends of a chunk wholly in view lie in its box at the
                     * children's plies, between its point nearest the eye and its farthest corner (squared distances) */
                    float pz1=b->z1,pz0=fminf(b->z1,fmaxf(b->z0+spacing,b->level*spacing));
                    float xa=(b->x0-f.center.x)*f.scale.x,xb=(b->x1-f.center.x)*f.scale.x,ya=(b->y0-f.center.y)*f.scale.y,yb=(b->y1-f.center.y)*f.scale.y;
                    float za=f.front+(pz0-f.front)*ds,zb=f.front+(pz1-f.front)*ds;
                    float lx=fminf(xa,xb),hx=fmaxf(xa,xb),ly=fminf(ya,yb),hy=fmaxf(ya,yb),lz=fminf(za,zb),hz=fmaxf(za,zb);
                    float nx=Clamp(eye.x,lx,hx)-eye.x,ny=Clamp(eye.y,ly,hy)-eye.y,nz=Clamp(eye.z,lz,hz)-eye.z;
                    float fx=fmaxf(fabsf(lx-eye.x),fabsf(hx-eye.x)),fy=fmaxf(fabsf(ly-eye.y),fabsf(hy-eye.y)),fz=fmaxf(fabsf(lz-eye.z),fabsf(hz-eye.z));
                    dlo=fmin(dlo,nx*nx+ny*ny+nz*nz);dhi=fmax(dhi,fx*fx+fy*fy+fz*fz);
                }
                if(!ci.everywhere){ci.g0=tree_cov_gx(clo_x);ci.g1=tree_cov_gx(chi_x);ci.h0=tree_cov_gy(clo_y);ci.h1=tree_cov_gy(chi_y);}
                /* LENGTH: the longest a line of it can be by the shader's measure (at its box's child-depth corners) */
                if(gamma>0){
                    float longest=0,w_least=INFINITY;
                    for(int corner=0;corner<4&&!ci.everywhere;corner++){
                        float zc=b->level<TREE_LOD_LEVELS-1?b->z1:fmaxf(b->z0+spacing,b->level*spacing);
                        float x=((corner&1?b->x1:b->x0)-f.center.x)*f.scale.x,y=((corner&2?b->y1:b->y0)-f.center.y)*f.scale.y;
                        float za=f.front+(zc-f.front)*ds,zp=f.front+(zc-spacing-f.front)*ds;
                        float wa=m.m3*x+m.m7*y+m.m11*za+m.m15,wp=m.m3*x+m.m7*y+m.m11*zp+m.m15;
                        if(wa<=1e-6f||wp<=1e-6f){longest=1e6f;break;}
                        float dx=((m.m0*x+m.m4*y+m.m8*za+m.m12)/wa-(m.m0*x+m.m4*y+m.m8*zp+m.m12)/wp)*half_w,dy=((m.m1*x+m.m5*y+m.m9*za+m.m13)/wa-(m.m1*x+m.m5*y+m.m9*zp+m.m13)/wp)*half_h;
                        longest=fmaxf(longest,sqrtf(dx*dx+dy*dy));w_least=fminf(w_least,wa);
                    }
                    if(ci.everywhere)longest=1e6f;
                    else longest+=2*exp2f(b->lsmax2*.5f)*px_unit/fmaxf(w_least,1e-6f);
                    ci.lmax=gamma*log2f(fmaxf(1,longest));
                }
                /* Its representatives (TreeBlock.rep): which are in view, their pixels and child ends. */
                float tile_x=(hi_x-lo_x)*.5f*W,tile_y=(hi_y-lo_y)*.5f*H;
                bool spread=ci.everywhere||tile_x>3||tile_y>3; /* a box over more than 3 tiles: its pixels follow its representatives */
                /* a chunk within about a tile of the map sees about one share: half its representatives do */
                int reps=b->reps>0?b->reps:1;if(!spread&&chunk_view==2&&ci.g1-ci.g0<1&&ci.h1-ci.h0<1&&reps>4)reps=4;
                int in=0;float weight=(float)edges/reps,len_sum=0;int measured=0;
                if(!tree_cov_grow((void**)&tree_cov_line_g,&tree_cov_line_capacity,4*(tree_cov_line_count+reps+1),sizeof(float)))goto planned;
                for(int r=0;r<reps;r++){
                    if(skip_bit&&(b->rep_mask[r]&skip_bit))continue; /* drawn by the presented depth's own layer */
                    const float *rp=b->rep[r];float w[2][4],px=0,py=0,pz=0;
                    /* a compact chunk wholly in view: the child end alone, but for two lines' lengths */
                    bool whole_line=spread||chunk_view==1||r<2;
                    for(int s2=whole_line?0:1;s2<2;s2++){
                        float x=(rp[3*s2]-f.center.x)*f.scale.x,y=(rp[3*s2+1]-f.center.y)*f.scale.y,z=f.front+(rp[3*s2+2]-f.front)*ds;
                        if(s2){px=x;py=y;pz=z;}
                        w[s2][0]=m.m0*x+m.m4*y+m.m8*z+m.m12;w[s2][1]=m.m1*x+m.m5*y+m.m9*z+m.m13;
                        w[s2][2]=m.m2*x+m.m6*y+m.m10*z+m.m14;w[s2][3]=m.m3*x+m.m7*y+m.m11*z+m.m15;
                    }
                    if(chunk_view==1&&!tree_max_segment_in_view(w[0],w[1],cull->mx,cull->my))continue;
                    float seg[4],len=1;
                    if(whole_line&&tree_cov_segment(w[0][0],w[0][1],w[0][3],w[1][0],w[1][1],w[1][3],half_w,half_h,seg)){
                        len=fmaxf(1,fmaxf(fabsf(seg[2]-seg[0]),fabsf(seg[3]-seg[1])));
                        if(spread){
                            int parts=(int)Clamp(ceilf(len/tile_px),1,8);float each=weight*len*line_px/parts;
                            for(int p2=0;p2<parts;p2++){
                                float u=(p2+.5f)/parts,sx=seg[0]+(seg[2]-seg[0])*u,sy=seg[1]+(seg[3]-seg[1])*u;
                                tree_cov_mass[tree_cov_tile_y(sy/half_h)*W+tree_cov_tile_x(sx/half_w)]+=each;
                            }
                        }
                    }
                    if(whole_line){len_sum+=len;measured++;}
                    float *lg=&tree_cov_line_g[4*tree_cov_line_count++];
                    if(w[1][3]>1e-6f){lg[0]=tree_cov_gx(w[1][0]/w[1][3]);lg[1]=tree_cov_gy(w[1][1]/w[1][3]);}else{lg[0]=lg[1]=NAN;} /* behind the eye: never thinned */
                    lg[2]=-far_decay*fmaxf(0,floorf(rp[5]/spacing+.5f)-far_start);lg[3]=weight;
                    if(gamma>0&&w[1][3]>1e-6f){ /* the shader's length: one ply's step at the child end, plus two territory sides */
                        float x=(rp[3]-f.center.x)*f.scale.x,y=(rp[4]-f.center.y)*f.scale.y,zp=f.front+(rp[5]-spacing-f.front)*ds;
                        float wp=m.m3*x+m.m7*y+m.m11*zp+m.m15,zl=0;
                        if(wp>1e-6f){float dx=(w[1][0]/w[1][3]-(m.m0*x+m.m4*y+m.m8*zp+m.m12)/wp)*half_w,dy=(w[1][1]/w[1][3]-(m.m1*x+m.m5*y+m.m9*zp+m.m13)/wp)*half_h;zl=sqrtf(dx*dx+dy*dy);}
                        lg[2]+=gamma*log2f(fmaxf(1,zl+2*exp2f(b->rep_code[r]*.125f-32)*px_unit/w[1][3]));
                    }
                    if(chunk_view==1){float dd=(px-eye.x)*(px-eye.x)+(py-eye.y)*(py-eye.y)+(pz-eye.z)*(pz-eye.z);dlo=fmin(dlo,dd);dhi=fmax(dhi,dd);} /* (partly in view: its representatives in view) */
                    in++;
                }
                /* Partly in view: its representatives in view estimate how many of its lines are (none: none
                 * counted, though it is still submitted, under its box's bound). */
                if(chunk_view==1){exact+=edges;ci.partial=true;}
                ci.samples=(int)(tree_cov_line_count-ci.first);
                ci.lines=weight*in;ci.points=points*ci.lines/(float)edges;
                if(!spread){
                    /* a compact box: its lines' pixels evenly over it (both depths), each as long as its representatives */
                    double mass=(double)ci.lines*(measured?len_sum/measured:1)*line_px;
                    tree_cov_splat_box((lo_x*.5f+.5f)*W,(lo_y*.5f+.5f)*H,(hi_x*.5f+.5f)*W,(hi_y*.5f+.5f)*H,mass);
                }
                in_view+=ci.lines;
                tree_detail_items[n]=(TreeDetailItem){.block=j|(d->context?1<<30:0),.share=1,.lines=edges>0,.points=points>0,.edges=edges,.prunes=points};
                tree_cov_items[n++]=ci;
            }
        }
        plan->count[i]=n-plan->first[i];
    }
planned:
    for(int i=0;i<draw_count&&i<16;i++)if(plan->first[i]+plan->count[i]>n)plan->count[i]=n-plan->first[i]>0?n-plan->first[i]:0;
    /* Each tile's line pixels (the boxes' 2D difference integrated: down the columns in place, then
     * along the row), and log2 of its density; an empty tile takes the least of its neighbours' (the
     * bilinear lookup must not raise the share of lines beside it), or the least of all. */
    float ld_floor=INFINITY;
    for(int y=0;y<H;y++){
        double row=0;
        for(int x=0;x<W;x++){
            if(y)tree_cov_diff[y*(W+1)+x]+=tree_cov_diff[(y-1)*(W+1)+x];
            row+=tree_cov_diff[y*(W+1)+x];tree_cov_mass[y*W+x]+=row;
            double rho=tree_cov_mass[y*W+x]/tile_area;
            tree_cov_ld[y*W+x]=rho>1e-12?(float)log2(rho):NAN;
            if(rho>1e-12)ld_floor=fminf(ld_floor,tree_cov_ld[y*W+x]);
        }
    }
    if(isinf(ld_floor))ld_floor=0;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        if(!isnan(tree_cov_ld[y*W+x]))continue;
        float best=INFINITY;
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
            int nx=x+dx,ny=y+dy;if(nx<0||ny<0||nx>=W||ny>=H)continue;
            if(tree_cov_mass[ny*W+nx]/tile_area>1e-12)best=fminf(best,tree_cov_ld[ny*W+nx]); /* lines of its own, not a filled tile */
        }
        tree_cov_ld[y*W+x]=isinf(best)?ld_floor:best;
    }
    tree_cov_pw[0]=W;tree_cov_ph[0]=H;memcpy(tree_cov_pyramid[0],tree_cov_ld,sizeof(float)*W*H);
    for(int l=1;l<TREE_COV_LEVELS;l++){
        int w=(tree_cov_pw[l-1]+1)/2,h=(tree_cov_ph[l-1]+1)/2;tree_cov_pw[l]=w;tree_cov_ph[l]=h;
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            float best=INFINITY;
            for(int dy=0;dy<2;dy++)for(int dx=0;dx<2;dx++){int sx=2*x+dx,sy=2*y+dy;if(sx<tree_cov_pw[l-1]&&sy<tree_cov_ph[l-1])best=fminf(best,tree_cov_pyramid[l-1][sy*tree_cov_pw[l-1]+sx]);}
            tree_cov_pyramid[l][y*w+x]=best;
        }
    }
    /* Samples of where the lines' child ends see the map: each item's representatives in view, each standing
     * for its share of the item's lines; and the least density each item's lines can see (its bound).
     * sample.value = log2 of the level L at which it saturates. */
    if(!tree_cov_grow((void**)&tree_cov_sample,&tree_cov_sample_capacity,tree_cov_line_count+1,sizeof(TreeCoverSample)))n=0;
    tree_cov_sample_count=0;float ld_least=INFINITY;
    for(int t=0;t<W*H;t++)ld_least=fminf(ld_least,tree_cov_ld[t]);
    for(int i=0;i<n;i++){
        TreeCoverItem *ci=&tree_cov_items[i];const float *lg=&tree_cov_line_g[4*ci->first];long first=tree_cov_sample_count;
        for(int s2=0;s2<ci->samples;s2++){
            const float *one=lg+4*s2;float v=isnan(one[0])?-64.f:tree_cov_bilinear(one[0],one[1]);
            tree_cov_sample[tree_cov_sample_count++]=(TreeCoverSample){v-one[2],one[3]};
        }
        ci->ld_min=(ci->everywhere?ld_least:tree_cov_box_min(ci->g0,ci->h0,ci->g1,ci->h1))-ci->logw-ci->lmax;
        bool spread=ci->everywhere||ci->g1-ci->g0>1.5f||ci->h1-ci->h0>1.5f;
        float margin=spread&&k->spread_margin>=0?k->spread_margin:k->rep_margin;
        if(margin>=0&&tree_cov_sample_count>first){
            float least=INFINITY;for(long s3=first;s3<tree_cov_sample_count;s3++)least=fminf(least,tree_cov_sample[s3].value);
            ci->ld_min=fmaxf(ci->ld_min,least-margin);ci->spread=spread;
        }
        ci->first=(int)first;ci->samples=(int)(tree_cov_sample_count-first);
    }
    /* The water level L: the lines kept, sum over samples of lines * min(1, L / 2^value), equal
     * MAX_EDGES. A log histogram of the samples' values gives L in one pass. */
    double budget=full?total:q->max_edges*total,level=INFINITY;
    if(!full&&in_view>budget&&n>0){
        if(budget<1)level=0;
        else{
            float vmin=INFINITY,vmax=-INFINITY;
            for(long s=0;s<tree_cov_sample_count;s++){vmin=fminf(vmin,tree_cov_sample[s].value);vmax=fmaxf(vmax,tree_cov_sample[s].value);}
            memset(tree_cov_hist_lines,0,sizeof(tree_cov_hist_lines));memset(tree_cov_hist_rate,0,sizeof(tree_cov_hist_rate));
            double l0=vmin,l1=fmax(vmax,vmin+1e-3),scale=TREE_COV_BINS/(l1-l0),rate_total=0;
            for(long s=0;s<tree_cov_sample_count;s++){
                const TreeCoverSample *one=&tree_cov_sample[s];int bin=(int)fmin(TREE_COV_BINS-1,fmax(0,(one->value-l0)*scale));
                double rate=one->lines*exp2f(-one->value);tree_cov_hist_lines[bin]+=one->lines;tree_cov_hist_rate[bin]+=rate;rate_total+=rate;
            }
            /* Suffix sums (positive terms only: no cancellation): after the loop, tree_cov_hist_rate[b] is the
             * rate of the samples in bins above b, which are still thinned at bin b's upper edge. */
            double above=0;
            for(int bin=TREE_COV_BINS-1;bin>=0;bin--){double own=tree_cov_hist_rate[bin];tree_cov_hist_rate[bin]=above;above+=own;}
            /* below the lowest saturation level every sample is thinned: kept = L * rate_total */
            double edge=exp2(l0),kept_prev=edge*rate_total,full_lines=0;
            if(budget<=kept_prev)level=budget/rate_total;
            else for(int bin=0;bin<TREE_COV_BINS;bin++){
                double hi=exp2(l0+(bin+1)/scale);
                full_lines+=tree_cov_hist_lines[bin];
                double kept=full_lines+hi*tree_cov_hist_rate[bin];
                if(kept>=budget||bin==TREE_COV_BINS-1){level=edge+(hi-edge)*fmin(1,fmax(0,(budget-kept_prev)/fmax(kept-kept_prev,1e-9)));break;}
                edge=hi;kept_prev=kept;
            }
        }
    }
    /* The share map, log2(L / rho) per tile: +60 everywhere when nothing is thinned. */
    double thinned=0,log_level=isinf(level)?0:level<=0?-200:log2(level);
    for(int t=0;t<W*H;t++){
        float v=isinf(level)?60.f:(float)fmax(-60,fmin(60,log_level-tree_cov_ld[t]));
        tree_cov_log[t]=v;thinned+=v<0;
    }
    tree_cov_upload();
    /* Submit of each chunk the prefix its largest share can reach (with the fade band), and count what is kept. */
    double kept_total=0,submitted=0;int deepest=0;float reach=1+k->band*.5f;
    for(int i=0;i<n;i++){
        TreeDetailItem *it=&tree_detail_items[i];TreeCoverItem *ci=&tree_cov_items[i];
        const TreeBlockSet *set=&tree_block_sets[it->block>>30];const TreeBlock *b=&set->blocks[it->block&0x3fffffff];
        if(isinf(level))kept_total+=ci->lines;
        if(!isinf(level)&&set->keyed==2){
            float bound=exp2f(fminf(0,(float)log_level-ci->ld_min+TREE_COV_MARGIN));
            float x=log2f(fmaxf(fminf(1,bound*reach),1e-30f))-b->lkmax;
            it->edges=it->lines?(int)tree_chunk_count(b->edge_at,x,true):0;it->prunes=it->points?(int)tree_chunk_count(b->point_at,x,true):0;
        }
        submitted+=it->edges+it->prunes;
        if(it->edges){int p=(int)lroundf(b->z1/spacing);if(p>deepest)deepest=p;}
    }
    if(!isinf(level))kept_total=level<=0?0:fmin(in_view,budget); /* the solve's own count (to the histogram's resolution) */
    plan->items=n;plan->kept=(float)kept_total;plan->submitted=(float)submitted;plan->deepest=deepest;
    /* The read-out and the shader's figures, as tree_max_plan leaves them (no distance cut: the cut is "none"). */
    dhi=sqrt(dhi);dlo=isinf(dlo)?dlo:sqrt(dlo); /* (squared until here) */
    double fade_far=dhi,fade_near=isinf(dlo)?0:dlo;
    mf->outer=1e30f;mf->inv_band=1;mf->eye=eye;
    mf->fade_k=full||!(fade_far>fade_near)?0:(float)(4*q->fade/(fade_far-fade_near));mf->fade_near=(float)fade_near;
    mf->px_unit=height*.5f/tanf(c.fovy*DEG2RAD*.5f)*sqrtf(fabsf(f.scale.x*f.scale.y));
    mf->total=total;mf->in_view=in_view;mf->budget=budget;mf->drawn=isinf(level)?in_view:fmin(in_view,kept_total);
    mf->dmin=isinf(dlo)?0:dlo;mf->dmax=dhi;mf->cut=INFINITY;mf->exact=exact;mf->deepest=deepest;mf->submitted=submitted;mf->items=n;
    tree_cov_last.level=level;tree_cov_last.thinned_tiles=thinned;tree_cov_last.far_start=far_start;
}
/* The frame's uniforms of both coverage programs, and the share map bound to texture unit 1. */
static void tree_cov_bind(Matrix mvp,TreeFocus f,float reveal_limit,const float point[3],const float levels[][4],const TreeCoverTuning *k,float point_fraction,const float back[4]){
    const TreeMaxFrame *mf=&tree_max_frame;
    float band[4]={0,0,mf->fade_k,mf->fade_near},eye[3]={mf->eye.x,mf->eye.y,mf->eye.z},extra[4]={point_fraction,mf->px_unit,0,0};
    float rule[4]={k->band,k->glow,tree_cov_last.far_start,k->far_plies>0?k->far_decay:0};int unit=1;
    const TreeProgram *programs[2]={&tree_cov_lines,&tree_cov_points};
    for(int i=0;i<2;i++){
        tree_program_frame_levels(programs[i],mvp,f,reveal_limit,0,point,levels);
        rlSetUniform(programs[i]->band,band,SHADER_UNIFORM_VEC4,1);rlSetUniform(programs[i]->eye,eye,SHADER_UNIFORM_VEC3,1);
        rlSetUniform(programs[i]->extra,extra,SHADER_UNIFORM_VEC4,1);rlSetUniform(programs[i]->rule,rule,SHADER_UNIFORM_VEC4,1);
        rlSetUniform(programs[i]->map,&unit,SHADER_UNIFORM_INT,1);
        float shape[4]={k->length,tree_cov_half[0],tree_cov_half[1],0};rlSetUniform(tree_cov_shape_loc[i],shape,SHADER_UNIFORM_VEC4,1);
    }
    tree_program_back(&tree_cov_lines,back,tree_cov_half[0],tree_cov_half[1]);
    glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,tree_cov_texture);glActiveTexture(GL_TEXTURE0);
}
/* Before each layer: the union skip's two uniforms (tree.max_union_skip). The union drops the presented
 * depth's paths; the presented depth's own layer takes on the opacity of the union line it covered. */
static void tree_cov_layer(const TreeDraw *d){
    int mask=d->context&&tree_cov_skipping&&tree_cov_presented_depth>=3&&tree_cov_presented_depth<=10?1<<(tree_cov_presented_depth-3):0;
    float under=!d->context&&tree_cov_skipping&&d->first==tree_cov_presented_depth&&tree_cov_presented_depth>=3?tree_cov_union_alpha:0;
    const TreeProgram *programs[2]={&tree_cov_lines,&tree_cov_points};
    for(int i=0;i<2;i++){rlEnableShader(programs[i]->shader.id);rlSetUniform(tree_cov_skip_loc[i],&mask,SHADER_UNIFORM_INT,1);rlSetUniform(tree_cov_under_loc[i],&under,SHADER_UNIFORM_FLOAT,1);}
}
/* The frame's presented depth and the union layer's gain, before the plan (the union skip). */
static void tree_cov_presented(const TreeCoverTuning *k,int depth,float context_gain,bool live,bool full){
    tree_cov_skipping=k->union_skip&&live&&!full;tree_cov_presented_depth=depth;
    tree_cov_union_alpha=fminf(.8f,43.f/255.f*context_gain); /* the union's line opacity (tree_edge_alpha(true,..)) */
}
static void tree_cov_unbind(void){glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,0);glActiveTexture(GL_TEXTURE0);}
