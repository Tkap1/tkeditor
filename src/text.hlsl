struct Vertex {
	float4 position : SV_Position;
	float2 uv : TEXCOORD;
	float4 color : COLOR;
	float4 edges : TEXCOORD1;
};

Vertex vs(float4 rect : RECT, float2 uv : TEXCOORD, float4 color : COLOR, float4 sweep : SWEEP, uint id : SV_VertexID)
{
	float2 corner = float2(id & 1, id >> 1);
	Vertex v;
	v.position = float4(rect.xy + corner * rect.zw, 0, 1);
	v.uv = uv + corner / 32.0;
	v.edges = 0;
	if (sweep.w < 0) {
		// Pixel coordinates about the center and half-size of the inner box.
		v.edges = float4((2*corner-1)*uv, uv-sweep.y-sweep.x);
		v.uv = float2(sweep.w-1, sweep.x);
	} else if (sweep.w > 0) {
		// Pick the exact same pair of vertices on both sides of each join.
		float2 center = corner.x ? rect.zw : rect.xy;
		float2 normal = corner.x ? sweep.xy : uv;
		v.position.xy = center + normal * (2*corner.y-1);
		v.uv = -1;
		uint caps = (uint)sweep.w - 1;
		v.edges.xy = float2(corner.y, 1-corner.y);
		v.edges.z = (caps & 1) ? corner.x : 1;
		v.edges.w = (caps & 2) ? 1-corner.x : 1;
	}
	v.color = color;
	v.color.a += corner.x * sweep.z;
	return v;
}

Texture2D atlas;
SamplerState nearest;
float4 ps(Vertex v) : SV_Target
{
	float mask;
	if (v.uv.x < -1.25) {
		float2 d = abs(v.edges.xy) - v.edges.zw;
		float dist = length(max(d,0)) + min(max(d.x,d.y),0) - v.uv.y;
		float feather = -1-v.uv.x;
		mask = 1-smoothstep(-feather,feather,dist);
	} else if (v.uv.x < 0) {
		float4 dx = ddx(v.edges), dy = ddy(v.edges);
		float4 pixel = max(sqrt(dx*dx+dy*dy), 1e-8);
		float4 coverage = smoothstep(0, 2*pixel, v.edges);
		mask = min(coverage.x,coverage.y) * min(coverage.z,coverage.w);
	} else mask = atlas.SampleLevel(nearest, v.uv, 0).r;
	return float4(v.color.rgb, v.color.a * mask);
}
