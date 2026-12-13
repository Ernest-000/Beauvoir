#version 400

#ifdef _VERTEX_

layout(location=0) in vec3 in_position;
layout(location=1) in vec2 in_uvs;

uniform mat4 bvr_transform;

layout(std140) uniform bvr_camera {
	mat4 bvr_projection;
	mat4 bvr_view;
};

out V_DATA vertex;

void main() {	
	gl_Position = bvr_transform * vec4(in_position, 1.0);
	
	vertex.position = vec3(bvr_transform[3].xyz) / 2.0;
	vertex.uvs = in_uvs;
}

#endif

#ifdef _FRAGMENT_

in V_DATA vertex;

uniform sampler2D bvr_composite;
uniform sampler2DArray bvr_texture;

uniform int bvr_layer;

vec4 lblend(vec4 composite, vec4 pixel, L_DATA layer){
	float as = pixel.a * layer.opacity; // src alpha
	if(as <= 0.0f) return composite; // when invisible

	vec3 blend;
	switch(layer.blend){
		case 3: blend = min(composite.rgb, pixel.rgb); break; // darken
		case 4: blend = composite.rgb * pixel.rgb; break; // multiply
		case 8: blend = max(composite.rgb, pixel.rgb); break; // lighten
		case 9: blend = mix(composite.rgb, vec3(1.0), pixel.rgb); break; // screen
		case 13: // overlay
			vec3 m = composite.rgb * pixel.rgb;
			blend = mix(2.0 * m, 2.0 * (composite.rgb + pixel.rgb - m), step(0.5, composite.rgb));
			break;
		default: blend = pixel.rgb; break; // normal and passthrough
	}

	float ar = as;
	vec3 csrc = mix(composite.rgb, blend, ar);
	return vec4(csrc, ar);
}

void main() {
	L_DATA layer = create_layer(bvr_layer);

	vec4 composite = texture(bvr_composite, vertex.uvs);
	vec4 pixel = texture(bvr_texture, vec3(vertex.uvs, layer.index));

	gl_FragColor = lblend(composite, pixel, layer);
	// gl_FragColor = vec4(layer.opacity);
}

#endif
