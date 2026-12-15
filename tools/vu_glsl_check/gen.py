#!/usr/bin/env python3
"""The compute shader of check.cpp: the arithmetic's text taken from the two sources as they are."""
import os, sys
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
t = open(os.path.join(R, 'src/render/mrp_tfrag_gpu.cpp')).read()
tf = t[t.index('float ftz(float x) {'):t.index('// a double narrowed to a float toward zero')]
m = open(os.path.join(R, 'src/mrp/mrp_batch.cpp')).read()
k = 'const char* const kVuGlsl = R"('
a = m.index(k) + len(k)
vu = m[a:m.index(')";', a)]
open(sys.argv[1], 'w').write('''#version 460 core
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer I{uvec4 i[];};
layout(std430,binding=1) writeonly buffer O{uint o[];};
''' + tf + vu + '''
void main(){ uint n=gl_GlobalInvocationID.x; uvec4 v=i[n]; float a=uintBitsToFloat(v.x), b=uintBitsToFloat(v.y);
 double da=packDouble2x32(uvec2(v.z,(v.x&0x800fffffu)|0x3ff00000u|((v.x>>4)&0x00700000u))), db=packDouble2x32(uvec2(v.w,(v.y&0x800fffffu)|0x3ff00000u));
 uint k=n*8u; o[k]=floatBitsToUint(mulz(a,b)); o[k+1u]=floatBitsToUint(divz(a,b)); o[k+2u]=floatBitsToUint(vu_mul(a,b)); o[k+3u]=floatBitsToUint(vu_div(v.x,v.y));
 uvec2 d=unpackDouble2x32(dmulz(da,db)); o[k+4u]=d.x; o[k+5u]=d.y; o[k+6u]=floatBitsToUint(addz(a,b)); o[k+7u]=floatBitsToUint(vu_add(a,b)); }
''')
