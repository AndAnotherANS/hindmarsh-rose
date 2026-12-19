#include "capd/capdlib.h"
#include "include/HSet.h"
#include <optional>

namespace hindmarsh_rose
{

    namespace
    {

        // Logging function to CSV file
        void logBoxResult(
            std::ostream *log_out,
            const HRSectionHSet &src,
            const HRSectionHSet &dst,
            const char *mode,
            double u_lo, double u_hi,
            double s_lo, double s_hi,
            const IVector &dst_coords,
            bool passed)
        {
            if (!log_out)
                return;
            interval u_phys = dst.c3[dst.sec.u_idx] + dst_coords[1];
            interval s_phys = dst.c3[dst.sec.s_idx] + interval(dst.slope) * dst_coords[1] + dst_coords[2];
            (*log_out) << src.name << "," << dst.name << "," << src.sec.name << "," << dst.sec.name << ","
                       << mode << "," << (passed ? 1 : 0) << ","
                       << std::setprecision(15)
                       << u_lo << "," << u_hi << "," << s_lo << "," << s_hi << ","
                       << toDouble(dst_coords[1].leftBound()) << "," << toDouble(dst_coords[1].rightBound()) << ","
                       << toDouble(dst_coords[2].leftBound()) << "," << toDouble(dst_coords[2].rightBound()) << ","
                       << toDouble(u_phys.leftBound()) << "," << toDouble(u_phys.rightBound()) << ","
                       << toDouble(s_phys.leftBound()) << "," << toDouble(s_phys.rightBound()) << "\n";
        }

    } // namespace

    // Convert HSet coordinates (u, s) to phase space coordinates (x, y, z) using the HSet's transformation matrices
    C0TripletonSet HSetToDynSet(const HRSectionHSet &hset, double u_lo, double u_hi, double s_lo, double s_hi)
    {
        interval u_iv(u_lo, u_hi);
        interval s_iv(s_lo, s_hi);

        // Centers
        interval u_mid = u_iv.mid();
        interval s_mid = s_iv.mid();

        // Upper bound on radius
        double u_rad = capd::abs(u_iv - u_mid).rightBound();
        double s_rad = capd::abs(s_iv - s_mid).rightBound();

        IVector center(hset.c3);
        center[hset.sec.u_idx] += u_mid;
        center[hset.sec.s_idx] += interval(hset.slope) * u_mid + s_mid;

        IVector rbox(3);
        rbox[0] = interval(0.0);
        rbox[1] = interval(-u_rad, u_rad);
        rbox[2] = interval(-s_rad, s_rad);

        return C0TripletonSet(center, hset.C_src, rbox);
    }

    // Verify interior condition (76) and (77) using adaptive subdivision of the HSet's (u, s) box
    bool verifyAdaptiveInterior(
        const HRSectionHSet &src,
        const HRSectionHSet &dst,
        IPoincareMap &pm,
        double u_lo, double u_hi,
        double s_lo, double s_hi,
        int depth, int max_depth,
        std::ostream *log_out)
    {
        double delta_u = u_hi - u_lo;
        double delta_s = s_hi - s_lo;

        // Guard against blow-up (maybe not needed since we use try/catch anyways)
        bool too_big = (delta_u > 1.0e-3) || (delta_s > 1.0e-3);
        std::optional<IVector> converted;
        try
        {
            if (!too_big)
            {
                C0TripletonSet dynSet = HSetToDynSet(src, u_lo, u_hi, s_lo, s_hi);
                interval returnTime;

                // Integrate the box
                converted = pm(dynSet, dst.c3, dst.A_dst, returnTime);

                // Log the result and return true if the interior condition is satisfied
                if (converted && dst.checkInsideCondition(*converted))
                {
                    logBoxResult(log_out, src, dst, "interior", u_lo, u_hi, s_lo, s_hi, *converted, true);
                    return true;
                }
            }
        }
        // If integration failed for any reason, continue and subdivide the box further
        catch (const std::exception &){}

        // If we reached the maximum depth of subdivision, log the failure and return false
        if (depth >= max_depth)
        {
            if (converted)
            {
                logBoxResult(log_out, src, dst, "interior", u_lo, u_hi, s_lo, s_hi, *converted, false);
            }
            return false;
        }

        // If unstable direction is larger, subdivide along u; otherwise, subdivide along s
        if (delta_u > delta_s)
        {
            double u_mid = 0.5 * (u_lo + u_hi);
            return verifyAdaptiveInterior(src, dst, pm, u_lo, u_mid, s_lo, s_hi, depth + 1, max_depth, log_out) &&
                   verifyAdaptiveInterior(src, dst, pm, u_mid, u_hi, s_lo, s_hi, depth + 1, max_depth, log_out);
        }
        else
        {
            double s_mid = 0.5 * (s_lo + s_hi);
            return verifyAdaptiveInterior(src, dst, pm, u_lo, u_hi, s_lo, s_mid, depth + 1, max_depth, log_out) &&
                   verifyAdaptiveInterior(src, dst, pm, u_lo, u_hi, s_mid, s_hi, depth + 1, max_depth, log_out);
        }
    }

    bool verifyAdaptiveUnstableEdge(
        const HRSectionHSet &src,
        const HRSectionHSet &dst,
        IPoincareMap &pm,
        double u,
        double s_lo, double s_hi,
        int depth, int max_depth,
        bool side,
        std::ostream *log_out)
    {
        double delta_s = s_hi - s_lo;

        // Guard against blow-up (maybe not needed since we use tr/catch anyways)
        bool too_big = (delta_s > 1.0e-3);
        std::optional<IVector> converted;
        const char *mode = (u < 0.0) ? "left_edge" : "right_edge";
        try
        {
            if (!too_big)
            {
                C0TripletonSet dynSet = HSetToDynSet(src, u, u, s_lo, s_hi);
                interval returnTime;

                // Integrate the edge
                converted = pm(dynSet, dst.c3, dst.A_dst, returnTime);

                // Log the result and return true if the side condition is satisfied
                if (converted && dst.checkSideCondition(*converted, side ? 1 : 0))
                {
                    logBoxResult(log_out, src, dst, mode, u, u, s_lo, s_hi, *converted, true);
                    return true;
                }
            }
        }
        // If integration failed for any reason, continue and subdivide the box further
        catch (const std::exception &){}

        // If we reached the maximum depth of subdivision, log the failure and return false
        if (depth >= max_depth)
        {
            if (converted)
            {
                logBoxResult(log_out, src, dst, mode, u, u, s_lo, s_hi, *converted, false);
            }
            return false;
        }

        // Subdivide along the stable direction (unstable is fixed anyways)
        double s_mid = 0.5 * (s_lo + s_hi);
        return verifyAdaptiveUnstableEdge(src, dst, pm, u, s_lo, s_mid, depth + 1, max_depth, side, log_out) &&
               verifyAdaptiveUnstableEdge(src, dst, pm, u, s_mid, s_hi, depth + 1, max_depth, side, log_out);
    }

    // Check if the converted coordinates are outside the unstable radius
    // 0 - left side (u < -r_u), 1 - right side (u > r_u)
    bool HRSectionHSet::checkSideCondition(const IVector &converted, int side) const
    {
        interval u = converted[1];
        return side == 0 ? u < -interval(r_u) : u > interval(r_u);
    }

    // Check if the converted coordinates are either inside the stable radius or outside the unstable radius
    // This proves existence of q from (76) but we still have to check all boxes for (77)
    bool HRSectionHSet::checkInsideCondition(const IVector &converted) const
    {
        interval u = converted[1];
        interval s = converted[2];

        bool condition1 = (u.leftBound() > r_u) || (u.rightBound() < -r_u);
        bool condition2 = capd::abs(s) < interval(r_s);

        return (condition1 || condition2);
    }

} // namespace hindmarsh_rose
