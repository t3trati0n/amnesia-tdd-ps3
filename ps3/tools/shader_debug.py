# Adds debug views to a lit forward fragment shader (see gen_rsx_shaders.sh).
import sys
p = sys.argv[1]
s = open(p).read()
s = s.replace('uniform float uInverseGamma;', 'uniform float uInverseGamma;\nuniform float uPs3Debug;', 1)
has_n = "vec3 normal=" in s
has1 = "uniform vec4 uLightPositionRadius1;" in s
lights = "+".join(n for n in ["light0","light1","light2","light3"] if ("vec3 "+n+"=") in s) or "vec3(0.0)"
l1 = "light1" if "vec3 light1=" in s else "vec3(0.0)"
l123 = "+".join(n for n in ["light1","light2","light3"] if ("vec3 "+n+"=") in s) or "vec3(0.0)"
nn = "normal" if has_n else "normalize(vViewNormal)"
if has1:
    v13 = ("else if(uPs3Debug<13.5){"
           "vec3 a1=(uLightPositionRadius1.xyz-vViewPosition)*uLightPositionRadius1.w;"
           "vec3 a2=(uLightPositionRadius2.xyz-vViewPosition)*uLightPositionRadius2.w;"
           "vec3 a3=(uLightPositionRadius3.xyz-vViewPosition)*uLightPositionRadius3.w;"
           "d=vec3(clamp(1.0-dot(a1,a1),0.0,1.0),clamp(1.0-dot(a2,a2),0.0,1.0),"
           "clamp(1.0-dot(a3,a3),0.0,1.0));}\n"
           "else if(uPs3Debug<14.5)d=uLightColor1.rgb;\n")
else:
    v13 = "else if(uPs3Debug<14.5)d=vec3(0.0);\n"
# Views: 0 normal, 1 diffuse*vertex colour, 2 vertex colour, 3 view normal,
# 4 final normal, 5 all lights x2, 6 texture, 7 light0 colour, 8 light0
# 1-(d/r)^2, 9 (N.L, geometric N.L, count/4), 10 light0 dir, 11 |viewPos|/10,
# 12 light1 x4, 13 slots 1..3 1-(d/r)^2 as RGB, 14 light1 colour,
# 15 lights 1..3 x4.
dbg = """if(uPs3Debug>0.5){
vec3 d=litColor;
if(uPs3Debug<1.5)d=diffuseSample.rgb;
else if(uPs3Debug<2.5)d=vVertexColor.rgb;
else if(uPs3Debug<3.5)d=normalize(vViewNormal)*0.5+0.5;
else if(uPs3Debug<4.5)d=""" + nn + """*0.5+0.5;
else if(uPs3Debug<5.5)d=(""" + lights + """)*2.0;
else if(uPs3Debug<6.5)d=texture2D(uDiffuseMap,vUv).rgb;
else if(uPs3Debug<7.5)d=uLightColor0.rgb;
else if(uPs3Debug<11.5){
vec3 ld=uLightPositionRadius0.xyz-vViewPosition;
vec3 sd=ld*uLightPositionRadius0.w;
float q=dot(sd,sd);
vec3 nn=""" + nn + """;
if(uPs3Debug<8.5)d=vec3(clamp(1.0-q,0.0,1.0));
else if(uPs3Debug<9.5)d=vec3(max(dot(nn,normalize(ld)),0.0),max(dot(normalize(vViewNormal),normalize(ld)),0.0),uActiveLightCount*0.25);
else if(uPs3Debug<10.5)d=clamp(normalize(ld)*0.5+0.5,0.0,1.0);
else d=clamp(abs(vViewPosition)*0.1,0.0,1.0);
}
else if(uPs3Debug<12.5)d=""" + l1 + """*4.0;
""" + v13 + """else d=(""" + l123 + """)*4.0;
gl_FragColor=vec4(d,1.0);return;}
gl_FragColor=vec4(litColor,diffuseSample.a);"""
s = s.replace('gl_FragColor=vec4(litColor,diffuseSample.a);', dbg, 1)
open(p, 'w').write(s)
