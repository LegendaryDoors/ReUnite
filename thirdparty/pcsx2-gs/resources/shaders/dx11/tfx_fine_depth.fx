// SPDX-License-Identifier: GPL-3.0+
// ReUnite: added after tfx.fx for the vertex shader while the FineDepth option is on. In a
// file of its own, tfx.fx stays as it is, and with it the keys of the pixel shaders in every shader cache.
// Z's fraction in 16ths (GSState.cpp, packed XYZF2 for a 16-bit depth buffer) comes in the second byte of FOG; 0 when
// there is none.

#ifdef VERTEX_SHADER

VS_OUTPUT vs_main_fine_depth(VS_INPUT input)
{
	VS_OUTPUT output = vs_main(input);
	output.p.z += input.f.g * (255.0f / 16.0f) * exp2(-32.0f);
	return output;
}

#endif
