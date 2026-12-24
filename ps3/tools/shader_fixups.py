#!/usr/bin/env python3
"""PS3 fixups for the generated forward fragment programs.

Texture fetches that cgc places inside an IF block come back black on the
RSX path (seen in RPCS3), so fetch unconditionally and select the result."""
import re, sys

for path in sys.argv[1:]:
    s = open(path).read()
    o = s
    # vec4 x=uHasDiffuse>0.5\n?texture2D(uDiffuseMap,vUv):vec4(1.0);
    s = re.sub(r'vec4 (\w+)=uHasDiffuse>0\.5\s*\?texture2D\(uDiffuseMap,vUv\):vec4\(1\.0\);',
               r'vec4 \1=mix(vec4(1.0),texture2D(uDiffuseMap,vUv),step(0.5,uHasDiffuse));', s)
    # if(uAuxMode>1.5)\nemission= vglMul(texture2D(uAuxMap,vUv).rgb,uIlluminationAmount);
    s = re.sub(r'if\(uAuxMode>1\.5\)\s*emission= vglMul\(texture2D\(uAuxMap,vUv\)\.rgb,uIlluminationAmount\);',
               r'emission=texture2D(uAuxMap,vUv).rgb*(uIlluminationAmount*step(1.5,uAuxMode));', s)
    if s != o:
        open(path, 'w').write(s)
