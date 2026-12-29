struct Vertex {
	float4 position : SV_Position;
	float2 uv : TEXCOORD;
	float4 color : COLOR;
};

Vertex vs(float4 rect : RECT, float2 uv : TEXCOORD, float4 color : COLOR, uint id : SV_VertexID)
{
	float2 corner = float2(id & 1, id >> 1);
	Vertex v;
	v.position = float4(rect.xy + corner * rect.zw, 0, 1);
	v.uv = uv + corner / 32.0;
	v.color = color;
	return v;
}

Texture2D atlas;
SamplerState nearest;
float4 ps(Vertex v) : SV_Target
{
	return float4(v.color.rgb, v.color.a * atlas.Sample(nearest, v.uv).r);
}
