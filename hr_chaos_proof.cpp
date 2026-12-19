#include <iostream>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <string>
#include <vector>
#include <atomic>
#include <chrono>
#include <cmath>
#include <algorithm>
#include "capd/capdlib.h"
#include "include/HSet.h"

using namespace capd;
using namespace std;
using namespace hindmarsh_rose;

IMap getHRMap()
{
    IMap vf("par:a,b,c,d,s,xR,r,I;var:x,y,z;fun:y-a*x*x*x+b*x*x-z+I, c-d*x*x-y, r*(s*(x-xR)-z);");
    vf.setParameter("a", interval(1));
    vf.setParameter("b", interval(3));
    vf.setParameter("c", interval(1));
    vf.setParameter("d", interval(5));
    vf.setParameter("s", interval(4));
    vf.setParameter("xR", interval(-8) / interval(5));
    vf.setParameter("r", interval(5) / interval(1000)); // time scale separation parameter
    vf.setParameter("I", (interval(325, 325) / interval(100)) + interval(-1e-10, 1e-10)); // bifurcation parameter, small interval around 3.25
    return vf;
}

bool verifyCoveringRelation(
    const HRSectionHSet& src, 
    const HRSectionHSet& dst,
    bool orientationReversing, // whether the edges are mapped to opposite (reversed) sides of the target HSet
    std::ofstream& csv_file, // file to write CSV output to
    int initU, // number of initial subdivisions along the unstable direction
    int initS, // number of initial subdivisions along the stable direction
    int order // order of the Taylor method for ODE integration
) {
    auto t0 = chrono::steady_clock::now();
    std::atomic<bool> failed{false};
    int completed_u = 0;
    int report_every = std::max(1, initU / 10);
    auto cross_dir = (dst.sec.dir > 0) ? poincare::MinusPlus : poincare::PlusMinus;

    cout << "[START] " << src.name << " (" << src.sec.name << ") => "
         << dst.name << " (" << dst.sec.name << ")"
         << " | initU=" << initU << ", initS=" << initS << ", ord=" << order << endl;

    // check interior condition (76) and (77)
    #pragma omp parallel for schedule(dynamic)
    for (int iu = 0; iu < initU; ++iu)
    {
        // If other thread has already failed, skip the execution
        if (failed.load(std::memory_order_relaxed)) continue;
 
        // thread-local variables
        IMap vf_local = getHRMap();
        IOdeSolver solver(vf_local, order);
        ICoordinateSection sec_local(3, dst.sec.coord_idx, dst.sec.coord_val);
        IPoincareMap pm(solver, sec_local, cross_dir);
        bool local_ok = true;
        std::ostringstream local_buf;

        double u_lo = -src.r_u + (2.0 * src.r_u * iu) / initU;
        double u_hi = -src.r_u + (2.0 * src.r_u * (iu + 1)) / initU;
        for (int is = 0; is < initS && local_ok && !failed.load(std::memory_order_relaxed); ++is)
        {
            double s_lo = -src.r_s + (2.0 * src.r_s * is) / initS;
            double s_hi = -src.r_s + (2.0 * src.r_s * (is + 1)) / initS;
            local_ok = local_ok && verifyAdaptiveInterior(src, dst, pm, u_lo, u_hi, s_lo, s_hi, 0, 20, &local_buf);
        }
        // log results and update shared state
        #pragma omp critical
        {
            csv_file << local_buf.str();
            if (!local_ok) failed.store(true, std::memory_order_relaxed);
            completed_u++;
            if (completed_u % report_every == 0 || completed_u == initU) {
                double elapsed_s = chrono::duration<double>(chrono::steady_clock::now() - t0).count();
                cout << "  [" << src.name << " => " << dst.name << "] interior "
                     << completed_u << "/" << initU
                     << " (" << fixed << setprecision(0) << (100.0 * completed_u / initU) << "%)"
                     << " | elapsed=" << setprecision(2) << elapsed_s << "s" << endl;
            }
        }
    }

    // check edge conditions (78) and (79)
    if (!failed.load()) {
        #pragma omp parallel for schedule(dynamic)
        for (int is = 0; is < initS; ++is)
        {
            if (failed.load(std::memory_order_relaxed)) continue;
        
            // thread-local variables
            IMap vf_local = getHRMap();
            std::ostringstream local_buf;
            IOdeSolver solver(vf_local, order);
            ICoordinateSection sec_local(3, dst.sec.coord_idx, dst.sec.coord_val);
            IPoincareMap pm(solver, sec_local, cross_dir);
            bool local_ok = true;

            double s_lo = -src.r_s + (2.0 * src.r_s * is) / initS;
            double s_hi = -src.r_s + (2.0 * src.r_s * (is + 1)) / initS;

            local_ok = local_ok && verifyAdaptiveUnstableEdge(src, dst, pm, -src.r_u, s_lo, s_hi, 0, 12, orientationReversing ? true : false, &local_buf);
            local_ok = local_ok && verifyAdaptiveUnstableEdge(src, dst, pm,  src.r_u, s_lo, s_hi, 0, 12, orientationReversing ? false : true, &local_buf);
            
            // log results and update shared state
            #pragma omp critical
            {
                csv_file << local_buf.str();
                if (!local_ok) failed.store(true, std::memory_order_relaxed);
            }
        }
    }

    csv_file.flush();
    bool ok = !failed.load();
    double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
    cout << (ok ? "[PASS] " : "[FAIL] ")
         << src.name << " => " << dst.name
         << " | ms=" << fixed << setprecision(0) << ms << endl;
    return ok;
}

int main(int argc, char* argv[]) {
    string csv_path = (argc > 1) ? argv[1] : "hset_boxes_multisec.csv";

    // Three transverse Poincaré sections around the spike & recovery cycle:
    //   S0: x =  0.0, dx/dt > 0  (spike upstroke)
    //   S1: x = -0.5, dx/dt < 0  (spike downstroke)
    //   S2: y = -3.0, dy/dt > 0  (slow recovery)
    SectionDef S0{"S0", 0,  0.0, +1, 2, 1}; // coords (u=z, s=y)
    SectionDef S1{"S1", 0, -0.5, -1, 2, 1}; // coords (u=z, s=y)
    SectionDef S2{"S2", 1, -3.0, +1, 2, 0}; // coords (u=z, s=x)

    // Quadratic invariant-curve approximations on each section obtained using python approximation scripts
    // iterating poincare map contracts points to this invariant curve
    auto eval_quad = [](double c2, double c1, double c0, double u) { return (c2 * u + c1) * u + c0; };
    auto slope_quad = [](double c2, double c1, double u) { return 2.0 * c2 * u + c1; };

    // S0: y*(z)
    auto y0_s = [&](double z) { return eval_quad(-0.04682271, 0.93299976, -2.05725174, z); };
    auto m0_s = [&](double z) { return slope_quad(-0.04682271, 0.93299976, z); };
    // S1: y1*(z)
    auto y1_s = [&](double z) { return eval_quad(1.49142328, -7.19417114, 3.59818963, z); };
    auto m1_s = [&](double z) { return slope_quad(1.49142328, -7.19417114, z); };
    // S2: x2*(z)
    auto x2_s = [&](double z) { return eval_quad(0.00734196, -0.16182552, -0.43299041, z); };
    auto m2_s = [&](double z) { return slope_quad(0.00734196, -0.16182552, z); };

    // Disjoint HSets on S0:
    HRSectionHSet M0("M0", S0, 3.23200, y0_s(3.23200), m0_s(3.23200), 0.03200, 5.0e-4); // [3.2000, 3.2640]
    HRSectionHSet N1("N1", S0, 3.28650, y0_s(3.28650), m0_s(3.28650), 0.00400, 5.0e-4); // [3.2825, 3.2905]
    HRSectionHSet N0("N0", S0, 3.29510, y0_s(3.29510), m0_s(3.29510), 0.00390, 5.0e-4); // [3.2912, 3.2990]

    // Intermediate HSets on S1:
    HRSectionHSet K_M0("K_M0", S1, 3.30000, y1_s(3.30000), m1_s(3.30000), 0.03000, 2.0e-3); // [3.2700, 3.3300]
    HRSectionHSet K_N1("K_N1", S1, 3.35485, y1_s(3.35485), m1_s(3.35485), 0.00335, 5.0e-4); // [3.3515, 3.3582]
    HRSectionHSet K_N0("K_N0", S1, 3.36320, y1_s(3.36320), m1_s(3.36320), 0.00330, 5.0e-4); // [3.3599, 3.3665]

    // Intermediate HSets on S2:
    HRSectionHSet L_M0("L_M0", S2, 3.27200, x2_s(3.27200), m2_s(3.27200), 0.01750, 2.0e-4); // [3.2545, 3.2895]
    HRSectionHSet L_N1("L_N1", S2, 3.26385, x2_s(3.26385), m2_s(3.26385), 0.01035, 2.0e-4); // [3.2535, 3.2742]
    HRSectionHSet L_N0("L_N0", S2, 3.20350, x2_s(3.20350), m2_s(3.20350), 0.03550, 2.0e-4); // [3.1680, 3.2390]

    ofstream csv_file(csv_path);
    if (!csv_file) {
        cerr << "Failed to open CSV output file: " << csv_path << endl;
        return 1;
    }
    csv_file << setprecision(15);
    for (const auto& h : {M0, N1, N0, K_M0, K_N1, K_N0, L_M0, L_N1, L_N0}) {
        csv_file << "# hset," << h.name << "," << h.sec.name << ","
                 << h.sec.coord_idx << "," << h.sec.coord_val << ","
                 << h.sec.u_idx << "," << h.sec.s_idx << ","
                 << h.u_c << "," << h.s_c << "," << h.slope << ","
                 << h.r_u << "," << h.r_s << "\n";
    }
    csv_file << "src,dst,src_sec,dst_sec,mode,passed,u_in_lo,u_in_hi,s_in_lo,s_in_hi,"
             << "u_out_lo,u_out_hi,s_out_lo,s_out_hi,u_phys_lo,u_phys_hi,s_phys_lo,s_phys_hi\n" << flush;

    bool all_ok = true;

    // Hop 1: S0 -> S1 
    all_ok &= verifyCoveringRelation(M0, K_M0, false, csv_file, 400, 10, 20);
    all_ok &= verifyCoveringRelation(N1, K_N1, false, csv_file, 300,  5, 20);
    all_ok &= verifyCoveringRelation(N0, K_N0, false, csv_file, 600,  5, 20);

    // Hop 2: S1 -> S2 
    all_ok &= verifyCoveringRelation(K_M0, L_M0, false, csv_file, 600, 20, 20);
    all_ok &= verifyCoveringRelation(K_N1, L_N1, true,  csv_file, 300, 20, 20);
    all_ok &= verifyCoveringRelation(K_N0, L_N0, true,  csv_file, 300, 10, 20);

    // Hop 3: S2 -> S0 
    all_ok &= verifyCoveringRelation(L_M0, N1, false, csv_file, 300, 4, 20);
    all_ok &= verifyCoveringRelation(L_M0, N0, false, csv_file, 300, 4, 20);
    all_ok &= verifyCoveringRelation(L_N1, N1, false, csv_file, 200, 4, 20);
    all_ok &= verifyCoveringRelation(L_N1, N0, false, csv_file, 200, 4, 20);
    all_ok &= verifyCoveringRelation(L_N0, M0, false, csv_file, 300, 5, 20);

    // There are chains:
    // N0 -> K_N0 -> L_N0 -> M0 -> K_M0 -> L_M0 -> N0
    // N0 -> K_N0 -> L_N0 -> M0 -> K_M0 -> L_M0 -> N1
    // N1 -> K_N1 -> L_N1 -> N0
    // N1 -> K_N1 -> L_N1 -> N1
    // Hence N0 -> (N0, N1) and N1 -> (N0, N1)

    if (all_ok) {
        cout << "\nALL 11 COVERING RELATIONS PROVED" << endl;
    } else {
        cout << "\nSome covering relations failed to verify." << endl;
    }
    return all_ok ? 0 : 1;
}
