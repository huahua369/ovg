#version 450
#extension GL_EXT_scalar_block_layout : require
layout(row_major) uniform;
layout(row_major) buffer;

#line 22 0
struct uboGrad_0
{
    vec4  colors_0[32];
    float  stops_0[32];
    vec4  cp_0[2];
    ivec4 m_0;
    vec2 scale_0;
    uint count_0;
    int extend_0;
    int type_0;
};


#line 51
layout(binding = 0, set = 3)
layout(scalar) uniform block_uboGrad_0
{
    vec4  colors_0[32];
    float  stops_0[32];
    vec4  cp_0[2];
    ivec4 m_0;
    vec2 scale_0;
    uint count_0;
    int extend_0;
    int type_0;
}uboGrad_1;

#line 52
layout(binding = 0, set = 2)
uniform sampler2D source_0;


#line 91
vec4 gpu_stop_color_0(int i_0, out float offset_0)
{
    offset_0 = uboGrad_1.stops_0[i_0];
    return uboGrad_1.colors_0[i_0];
}


#line 109
vec4 gpu_eval_stops_0(int stop_count_0, float t_0, bool colr_0)
{
    float off_prev_0;
    vec4 col_prev_0 = gpu_stop_color_0(0, off_prev_0);
    if(t_0 <= off_prev_0)
    {

#line 114
        return col_prev_0;
    }

#line 114
    vec4 col_prev_1 = col_prev_0;

#line 114
    int i_1 = 1;
    for(;;)
    {

#line 115
        if(i_1 < stop_count_0)
        {
        }
        else
        {

#line 115
            break;
        }
        float off_0;
        vec4 col_0 = gpu_stop_color_0(i_1, off_0);
        if(t_0 <= off_0)
        {
            float span_0 = off_0 - off_prev_0;

#line 121
            float epsilon_0;
            if(colr_0)
            {

#line 122
                epsilon_0 = 0.0;

#line 122
            }
            else
            {

#line 122
                epsilon_0 = 9.99999997475242708e-07;

#line 122
            }

#line 122
            float f_0;
            if(span_0 > epsilon_0)
            {

#line 123
                f_0 = (t_0 - off_prev_0) / span_0;

#line 123
            }
            else
            {

#line 123
                f_0 = 0.0;

#line 123
            }
            vec4 pm_0 = mix(col_prev_1, col_0, vec4(f_0));
            if((pm_0.w) > epsilon_0)
            {

#line 125
                col_prev_1 = pm_0;

#line 125
            }
            else
            {

#line 125
                col_prev_1 = vec4(0.0);

#line 125
            }

#line 125
            return col_prev_1;
        }

        off_prev_0 = off_0;

#line 115
        int _S1 = i_1 + 1;

#line 115
        col_prev_1 = col_0;

#line 115
        i_1 = _S1;

#line 115
    }

#line 130
    return col_prev_1;
}

float gpu_encode_srgb_0(float linear_0)
{

#line 133
    float _S2;

    if(linear_0 <= 0.00313080009073019)
    {

#line 135
        _S2 = 12.92000007629394531 * linear_0;

#line 135
    }
    else
    {

#line 135
        _S2 = 1.0549999475479126 * pow(linear_0, 0.4166666567325592) - 0.05499999970197678;

#line 135
    }

#line 135
    return _S2;
}

vec4 gpu_sample_colr_linear_0(float t_1)
{
    vec4 pm_1 = gpu_eval_stops_0(int(uboGrad_1.count_0), clamp(t_1, 0.0, 1.0), true);
    float _S3 = pm_1.w;

#line 141
    if(_S3 <= 0.0)
    {

#line 142
        return vec4(0.0);
    }
    vec3 linear_1 = clamp(pm_1.xyz / _S3, vec3(0.0), vec3(1.0));

    return vec4(vec3(gpu_encode_srgb_0(linear_1.x), gpu_encode_srgb_0(linear_1.y), gpu_encode_srgb_0(linear_1.z)) * _S3, _S3);
}

vec2 gpu_apply_minv_0(ivec4 m_1, vec2 v_0)
{
    vec4 mf_0 = vec4(m_1) * 0.0009765625;
    float _S4 = v_0.x;

#line 152
    float _S5 = v_0.y;

#line 152
    return vec2(mf_0.x * _S4 + mf_0.y * _S5, mf_0.z * _S4 + mf_0.w * _S5);
}


#line 97
float gpu_extend_t_0(float t_2, int extend_1)
{
    if(extend_1 == 1)
    {

#line 100
        return t_2 - floor(t_2);
    }
    else
    {

#line 102
        if(extend_1 == 2)
        {

#line 103
            float u_0 = t_2 - 2.0 * floor(t_2 * 0.5);

#line 103
            float _S6;
            if(u_0 > 1.0)
            {

#line 104
                _S6 = 2.0 - u_0;

#line 104
            }
            else
            {

#line 104
                _S6 = u_0;

#line 104
            }

#line 104
            return _S6;
        }

#line 99
    }

#line 106
    return clamp(t_2, 0.0, 1.0);
}


#line 161
vec4 gpu_sample_linear_0(vec2 renderCoord_0, vec2 box_0, int stop_count_1, int extend_2)
{



    vec2 _S7 = uboGrad_1.cp_0[0].xy;
    vec2 d_0 = uboGrad_1.cp_0[0].zw / box_0 - _S7 / box_0;
    float denom_0 = dot(d_0, d_0);
    if(denom_0 < 9.99999997475242708e-07)
    {

#line 169
        return vec4(0.0);
    }

#line 176
    return gpu_eval_stops_0(stop_count_1, gpu_extend_t_0(dot(gpu_apply_minv_0(uboGrad_1.m_0, (renderCoord_0 - _S7) / box_0), d_0) / denom_0, extend_2), false);
}


vec4 gpu_sample_radial_0(vec2 renderCoord_1, vec2 box_1, int stop_count_2, int extend_3)
{



    vec2 _S8 = uboGrad_1.cp_0[0].xy;

    vec2 cd_0 = uboGrad_1.cp_0[1].xy / box_1 - _S8 / box_1;
    float _S9 = box_1.x;

#line 188
    float r0_0 = uboGrad_1.cp_0[0].z / _S9;

    float dr_0 = uboGrad_1.cp_0[1].z / _S9 - r0_0;


    vec2 p_0 = gpu_apply_minv_0(uboGrad_1.m_0, (renderCoord_1 - _S8) / box_1);

    float A_0 = dot(cd_0, cd_0) - dr_0 * dr_0;
    float B_0 = -2.0 * (dot(p_0, cd_0) + r0_0 * dr_0);
    float C_0 = dot(p_0, p_0) - r0_0 * r0_0;

#line 197
    float t_3;


    if((abs(A_0)) > 9.99999997475242708e-07)
    {
        float disc_0 = B_0 * B_0 - 4.0 * A_0 * C_0;
        if(disc_0 < 0.0)
        {

#line 203
            return vec4(0.0);
        }

#line 204
        float sq_0 = sqrt(disc_0);


        float _S10 = - B_0;

#line 207
        float _S11 = 2.0 * A_0;

#line 207
        float t1_0 = (_S10 + sq_0) / _S11;
        float t2_0 = (_S10 - sq_0) / _S11;
        if((r0_0 + t1_0 * dr_0) >= 0.0)
        {

#line 209
            t_3 = t1_0;

#line 209
        }
        else
        {

#line 209
            t_3 = t2_0;

#line 209
        }

#line 200
    }
    else
    {

#line 213
        if((abs(B_0)) < 9.99999997475242708e-07)
        {

#line 213
            return vec4(0.0);
        }

#line 213
        t_3 = - C_0 / B_0;

#line 200
    }

#line 218
    return gpu_eval_stops_0(stop_count_2, gpu_extend_t_0(t_3, extend_3), false);
}

vec4 gpu_sample_sweep_0(vec2 renderCoord_2, vec2 box_2, int stop_count_3, int extend_4)
{

    vec2 rCoord_0 = renderCoord_2 / box_2;

    ivec4 m_2 = uboGrad_1.m_0;
    vec2 p0_0 = uboGrad_1.cp_0[0].xy / box_2;
    float a0_0 = uboGrad_1.cp_0[0].z;

    float span_1 = uboGrad_1.cp_0[0].w - a0_0;
    if((abs(span_1)) < 9.99999997475242708e-07)
    {

#line 231
        return vec4(0.0);
    }

    vec2 p_1 = gpu_apply_minv_0(m_2, normalize(rCoord_0 - p0_0));

    float ang_0 = (atan((p_1.y),(p_1.x))) / 3.14159274101257324;

#line 236
    float ang_1;
    if(ang_0 < 0.0)
    {

#line 237
        ang_1 = ang_0 + 2.0;

#line 237
    }
    else
    {

#line 237
        ang_1 = ang_0;

#line 237
    }


    return gpu_eval_stops_0(stop_count_3, gpu_extend_t_0((ang_1 - a0_0) / span_1, extend_4), false);
}


#line 314
vec4 gpu_paint_0(vec2 renderCoord_3, vec4 inSrc_0, vec3 inMatRow0_0, vec3 inMatRow1_0, int inPatType_0)
{
    vec2 box_3 = inSrc_0.xy;
    vec2 box_4 = box_3 * uboGrad_1.scale_0;

    int extend_5 = uboGrad_1.extend_0;
    int stop_count_4 = int(uboGrad_1.count_0);

#line 320
    vec4 col_1;

    switch(inPatType_0)
    {
    case 1:
        {

#line 325
            vec3 pv_0 = vec3(renderCoord_3.xy - box_3, 1.0);

#line 325
            col_1 = (texture((source_0), (vec2(dot(pv_0, inMatRow0_0), dot(pv_0, inMatRow1_0)) / inSrc_0.zw)));

#line 331
            break;
        }
    case 2:
        {

#line 331
            col_1 = gpu_sample_linear_0(renderCoord_3, box_4, stop_count_4, extend_5);


            break;
        }
    case 3:
        {

#line 334
            col_1 = gpu_sample_radial_0(renderCoord_3, box_4, stop_count_4, extend_5);


            break;
        }
    case 6:
        {

#line 337
            col_1 = gpu_sample_sweep_0(renderCoord_3, box_4, stop_count_4, extend_5);


            break;
        }
    default:
        {

#line 340
            col_1 = inSrc_0;

#line 340
            break;
        }
    }

#line 342
    float _S12 = col_1.w;

    return vec4(col_1.xyz * _S12, _S12);
}


#line 344
layout(location = 0)
out vec4 entryPointParam_fragMain_0;


#line 344
layout(location = 0)
in vec2 input_UV_0;


#line 344
layout(location = 1)
in vec4 input_Src_0;


#line 344
flat layout(location = 2)
in int input_PatType_0;


#line 344
flat layout(location = 3)
in float input_Opacity_0;


#line 344
layout(location = 4)
in vec3 input_MatRow0_0;


#line 344
layout(location = 5)
in vec3 input_MatRow1_0;

void main()
{

#line 347
    vec4 c_0;


    if(input_PatType_0 == 7)
    {

#line 350
        c_0 = gpu_sample_colr_linear_0(input_UV_0.x);

#line 350
    }
    else
    {

#line 352
        if(input_PatType_0 == 8)
        {

#line 352
            c_0 = gpu_sample_colr_linear_0(dot(vec3(gl_FragCoord.xy, 1.0), uboGrad_1.cp_0[0].xyz)) * (texture((source_0), (input_UV_0))).w;

#line 352
        }
        else
        {

#line 352
            c_0 = gpu_paint_0(gl_FragCoord.xy, input_Src_0, input_MatRow0_0, input_MatRow1_0, input_PatType_0);

#line 352
        }

#line 350
    }

#line 350
    entryPointParam_fragMain_0 = c_0 * input_Opacity_0;

#line 350
    return;
}

