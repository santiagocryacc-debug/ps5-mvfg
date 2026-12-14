    /* Selective SDR r18 from 37fd6c3, on the exact C7B3 source: one visible
     * warp only. Keep r17, both-visible means and the independent midpoint test
     * out of this candidate. The original still/UI rules below retain priority. */
    if (!hdr() && visA != visB && !hudBoth && !rejA && !rejB && !nearhud && !passing &&
        length(m) > 2.0 && tags.tag[slot_of(prev)] == prev &&
        !(exact && (uim(prev, p) || uim(pc.seq, p))) &&
        !(exact && ((inA && uim_at(prev, qA)) || (inB && uim_at(pc.seq, qB)))) &&
        !(marks && (tch(a0.a) || tch(b0.a))))
    {
        const uint crow = slot_of(pc.seq) * RN + uint(float(pc.rh) * 0.62) * RW;
        uint carI = crow + uint(float(pc.rw) * 0.44);
        float carD = -1.0;
        for (int j = 0; j < 5; ++j)
        {
            const uint i = crow + uint(float(pc.rw) * (0.44 + 0.03 * float(j)));
            const float d = uintBitsToFloat(snap.px[i].y);
            if (d > carD)
            {
                carD = d;
                carI = i;
            }
        }
        /* Native reversed depth, as MOTION r18 round 6: within twice the
         * anchor's distance. Do not introduce a new vehicle classifier. */
        if (carD > 0.0 && depth_at(pc.seq, r) >= 0.5 * carD)
        {
            const vec4 lone = visA ? cA : cB;
            const float err = min(mx3(ad3(lone, a0)), mx3(ad3(lone, b0)));
            bool shadowHold = du < 24.0 && err > du && err > min(71.0, max(25.0, 0.75 * du));
            if (!shadowHold)
            {
                vec4 meanA = vec4(0.0), meanB = vec4(0.0), meanLone = vec4(0.0);
                for (int k = 0; k < 4; ++k)
                {
                    const vec2 d = vec2((k & 1) != 0 ? 8.0 : -8.0, (k & 2) != 0 ? 8.0 : -8.0);
                    meanA += textureLod(frameA, (c + d) / fsz, 0.0);
                    meanB += textureLod(frameB, (c + d) / fsz, 0.0);
                    meanLone += visA ? textureLod(frameA, (qA + d) / fsz, 0.0)
                                     : textureLod(frameB, (qB + d) / fsz, 0.0);
                }
                const float stillMean = 63.75 * mx3(ad3(meanA, meanB));
                const float errorMean = 63.75 * min(mx3(ad3(meanLone, meanA)), mx3(ad3(meanLone, meanB)));
                shadowHold = stillMean < 24.0 && errorMean > min(71.0, max(16.0, 0.75 * stillMean));
            }
            if (shadowHold)
            {
                const vec2 carMotion = unpackHalf2x16(snap.px[carI].x) * pc.s;
                const vec2 holdA = c + pc.t * carMotion;
                const vec2 holdB = c - (1.0 - pc.t) * carMotion;
                const bool inHold = all(greaterThanEqual(holdA, vec2(0.0))) && all(lessThan(holdA, fsz)) &&
                                    all(greaterThanEqual(holdB, vec2(0.0))) && all(lessThan(holdB, fsz));
                if (dot(carMotion, carMotion) < 4096.0 && inHold &&
                    !(exact && (uim_at(prev, holdA) || uim_at(pc.seq, holdB))))
                {
                    const vec4 heldA = 255.0 * textureLod(frameA, holdA / fsz, 0.0);
                    const vec4 heldB = 255.0 * textureLod(frameB, holdB / fsz, 0.0);
                    if (!(marks && (tch(heldA.a) || tch(heldB.a))))
                        o = mix(heldA, heldB, pc.t);
                }
            }
        }
    }

