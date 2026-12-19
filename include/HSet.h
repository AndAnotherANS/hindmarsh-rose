#pragma once

#include <iostream>
#include <iomanip>
#include <ostream>
#include <string>
#include "capd/capdlib.h"

namespace hindmarsh_rose
{
    using namespace capd;
    using namespace std;

    struct SectionDef
    {
        SectionDef(const string &n, int idx, double val, int d, int u_idx_, int s_idx_)
            : sec(3, idx, val), name(n), coord_idx(idx), coord_val(val), dir(d), u_idx(u_idx_), s_idx(s_idx_) {}
        ICoordinateSection sec;
        string name;
        int coord_idx;    // 0=x, 1=y, 2=z
        double coord_val; // hyperplane value x_{coord_idx} = coord_val
        int dir;          // +1 (MinusPlus: increasing), -1 (PlusMinus: decreasing)
        int u_idx;        // unstable coordinate index on section
        int s_idx;        // stable coordinate index on section
    };

    class HRSectionHSet
    {
    public:
        string name;
        SectionDef sec;
        double u_c;    // center along sec.u_idx
        double s_c;    // center along sec.s_idx
        double slope;  // ds/du along invariant curve at (u_c, s_c)
        double r_u;    // radius in unstable direction
        double r_s;    // radius in stable direction
        IVector c3;    // 3D center on section
        IMatrix C_src; // HSet coordinates (sec, u, s) -> phase space (x, y, z)
        IMatrix A_dst; // phase space (x, y, z) -> HSet coordinates (sec, u, s)

        HRSectionHSet(const string &n, const SectionDef &section, double uc, double sc, double m, double ru, double rs)
            : name(n), sec(section), u_c(uc), s_c(sc), slope(m), r_u(ru), r_s(rs), c3(3), C_src(3, 3), A_dst(3, 3)
        {
            c3.clear();
            c3[sec.coord_idx] = interval(sec.coord_val);
            c3[sec.u_idx] = interval(u_c);
            c3[sec.s_idx] = interval(s_c);

            // Col 1: section normal e_{coord_idx}
            // Col 2: unstable tangent e_{u_idx} + slope * e_{s_idx}
            // Col 3: stable direction e_{s_idx}
            C_src.clear();
            C_src(sec.coord_idx + 1, 1) = interval(1.0);
            C_src(sec.u_idx + 1, 2) = interval(1.0);
            C_src(sec.s_idx + 1, 2) = interval(slope);
            C_src(sec.s_idx + 1, 3) = interval(1.0);

            // Inverse: (sec_offset, u_offset, s_offset)
            A_dst.clear();
            A_dst(1, sec.coord_idx + 1) = interval(1.0);
            A_dst(2, sec.u_idx + 1) = interval(1.0);
            A_dst(3, sec.s_idx + 1) = interval(1.0);
            A_dst(3, sec.u_idx + 1) = -interval(slope);
        }

        bool checkInsideCondition(const IVector &converted) const;

        // 0 - left side (u < -r_u), 1 - right side (u > r_u)
        bool checkSideCondition(const IVector &converted, int side) const;
    };

    bool verifyAdaptiveInterior(
        const HRSectionHSet &src,
        const HRSectionHSet &dst,
        IPoincareMap &pm,
        double u_lo, double u_hi,
        double s_lo, double s_hi,
        int depth, int max_depth,
        std::ostream *log_out = nullptr);

    bool verifyAdaptiveUnstableEdge(
        const HRSectionHSet &src,
        const HRSectionHSet &dst,
        IPoincareMap &pm,
        double u,
        double s_lo, double s_hi,
        int depth, int max_depth,
        bool side,
        std::ostream *log_out = nullptr);

    C0TripletonSet HSetToDynSet(const HRSectionHSet &hset, double u_lo, double u_hi, double s_lo, double s_hi);

} // namespace hindmarsh_rose
