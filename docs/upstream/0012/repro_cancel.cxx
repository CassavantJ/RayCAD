// Reproducer: how long a boolean cut runs on after its progress indicator starts to signal a user break.
//
// The program reads a STEP file, finds the holes of its first solid (coaxial groups of cylindrical faces with the
// material outside), and cuts each chosen hole with a cylinder 1.25 times its radius, as a "make this hole larger"
// edit does. The progress indicator passed to BRepAlgoAPI_Cut::Build starts to answer UserBreak() = true a given
// time after the start. The program prints when Build() returned and how long that was after the break began.
//
//   repro_cancel <file.stp> list                     the holes found, one line each
//   repro_cancel <file.stp> cut <hole> <break_s>     cut one hole, break after <break_s> seconds
//   repro_cancel <file.stp> scan <break_s>           cut every hole in turn, break after <break_s> seconds each
//
// Output of a cut: "hole <n>: build returned after <t> s; break began at <b> s; ran on <t - b> s after it; done=<0|1>".
// "ran on" is the number this reproducer is about: with the patch it is small (under about 2 s on the test part named
// in README.md), without it the cut can run on for minutes.
//
// Only public OCCT API is used; it builds against OCCT 8.0 (and needs nothing from the patch itself).

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <NCollection_IndexedMap.hxx>
#include <STEPControl_Reader.hxx>
#include <TopAbs.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax2.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;

double secondsSince(Clock::time_point theStart)
{
  return std::chrono::duration<double>(Clock::now() - theStart).count();
}

//! Answers UserBreak() = true once the given time has passed since construction.
class BreakAfter : public Message_ProgressIndicator
{
public:
  BreakAfter(Clock::time_point theStart, double theSeconds)
      : myStart(theStart),
        myAfter(theSeconds)
  {
  }

  bool UserBreak() override { return secondsSince(myStart) >= myAfter; }

  void Show(const Message_ProgressScope&, const bool) override {}

private:
  Clock::time_point myStart;
  double            myAfter;
};

struct Hole
{
  gp_Ax1           Axis;
  double           Radius = 0.0;
  double           TMin   = 1e300;
  double           TMax   = -1e300;
  std::vector<int> Faces; // 1-based indices in TopExp::MapShapes(solid, TopAbs_FACE) order
};

double axialParameter(const gp_Ax1& theAxis, const gp_Pnt& theP)
{
  return gp_Vec(theAxis.Location(), theP).Dot(gp_Vec(theAxis.Direction()));
}

double radialDistance(const gp_Ax1& theAxis, const gp_Pnt& theP)
{
  const gp_Vec aV(theAxis.Location(), theP);
  const gp_Vec aD(theAxis.Direction());
  return (aV - aD * aV.Dot(aD)).Magnitude();
}

//! True if the face's material lies outside its cylinder (a hole wall, not a boss).
bool isHoleWall(const TopoDS_Face& theFace, const gp_Cylinder& theCyl)
{
  BRepAdaptor_Surface aSurf(theFace);
  const double        aU = 0.5 * (aSurf.FirstUParameter() + aSurf.LastUParameter());
  const double        aV = 0.5 * (aSurf.FirstVParameter() + aSurf.LastVParameter());
  gp_Pnt              aP;
  gp_Vec              aDU, aDV;
  aSurf.D1(aU, aV, aP, aDU, aDV);
  gp_Vec aNormal = aDU.Crossed(aDV);
  if (theFace.Orientation() == TopAbs_REVERSED)
  {
    aNormal.Reverse();
  }
  const gp_Ax1 anAxis = theCyl.Axis();
  const gp_Vec aToP(anAxis.Location(), aP);
  const gp_Vec aDir(anAxis.Direction());
  const gp_Vec aRadial = aToP - aDir * aToP.Dot(aDir);
  return aNormal.Dot(aRadial) < 0.0; // the outward normal points at the axis
}

std::vector<Hole> findHoles(const TopoDS_Shape& theSolid)
{
  NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> aFaces;
  TopExp::MapShapes(theSolid, TopAbs_FACE, aFaces);
  std::vector<Hole> aHoles;
  for (int i = 1; i <= aFaces.Extent(); ++i)
  {
    const TopoDS_Face&  aFace = TopoDS::Face(aFaces(i));
    BRepAdaptor_Surface aSurf(aFace, false);
    if (aSurf.GetType() != GeomAbs_Cylinder)
    {
      continue;
    }
    const gp_Cylinder aCyl = aSurf.Cylinder();
    if (!isHoleWall(aFace, aCyl))
    {
      continue;
    }
    Hole* aHole = nullptr;
    for (Hole& aH : aHoles)
    {
      if (aH.Axis.IsParallel(aCyl.Axis(), 1e-9) && radialDistance(aH.Axis, aCyl.Location()) < 1e-6
          && std::abs(aH.Radius - aCyl.Radius()) < 1e-6)
      {
        aHole = &aH;
      }
    }
    if (aHole == nullptr)
    {
      aHoles.push_back(Hole());
      aHole         = &aHoles.back();
      aHole->Axis   = aCyl.Axis();
      aHole->Radius = aCyl.Radius();
    }
    aHole->Faces.push_back(i);
    for (TopExp_Explorer aV(aFace, TopAbs_VERTEX); aV.More(); aV.Next())
    {
      const double aT = axialParameter(aHole->Axis, BRep_Tool::Pnt(TopoDS::Vertex(aV.Current())));
      aHole->TMin     = std::min(aHole->TMin, aT);
      aHole->TMax     = std::max(aHole->TMax, aT);
    }
  }
  return aHoles;
}

//! Cuts the hole larger (1.25 times its radius, over its length and 0.5 radius past each end).
void cutHole(const TopoDS_Shape& theSolid, const Hole& theHole, int theIndex, double theBreakAfter)
{
  const double aRadius = 1.25 * theHole.Radius;
  const double aPast   = 0.5 * theHole.Radius;
  const double aT0     = theHole.TMin - aPast;
  const double aLength = (theHole.TMax + aPast) - aT0;
  const gp_Pnt aBase   = theHole.Axis.Location().Translated(gp_Vec(theHole.Axis.Direction()) * aT0);
  const TopoDS_Shape aTool =
    BRepPrimAPI_MakeCylinder(gp_Ax2(aBase, theHole.Axis.Direction()), aRadius, aLength).Shape();

  NCollection_List<TopoDS_Shape> anArgs, aTools;
  anArgs.Append(theSolid);
  aTools.Append(aTool);
  BRepAlgoAPI_Cut aCut;
  aCut.SetArguments(anArgs);
  aCut.SetTools(aTools);
  aCut.SetRunParallel(std::getenv("REPRO_PARALLEL") != nullptr);
  aCut.SetNonDestructive(true);

  const Clock::time_point                aStart = Clock::now();
  occ::handle<Message_ProgressIndicator> aProgress(new BreakAfter(aStart, theBreakAfter));
  aCut.Build(Message_ProgressIndicator::Start(aProgress));
  const double aTook = secondsSince(aStart);
  if (aTook < theBreakAfter)
  {
    int aNbFaces = 0;
    if (aCut.IsDone())
    {
      NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> aFaces;
      TopExp::MapShapes(aCut.Shape(), TopAbs_FACE, aFaces);
      aNbFaces = aFaces.Extent();
    }
    std::printf("hole %d: build returned after %.3f s, before the break began (%.3f s); done=%d faces=%d\n",
                theIndex,
                aTook,
                theBreakAfter,
                aCut.IsDone() ? 1 : 0,
                aNbFaces);
  }
  else
  {
    std::printf("hole %d: build returned after %.3f s; break began at %.3f s; ran on %.3f s after it; done=%d\n",
                theIndex,
                aTook,
                theBreakAfter,
                aTook - theBreakAfter,
                aCut.IsDone() ? 1 : 0);
  }
  std::fflush(stdout);
}
} // namespace

int main(int argc, char** argv)
{
  if (argc < 3)
  {
    std::fprintf(stderr,
                 "usage: %s <file.stp> list | cut <hole> <break_s> | scan <break_s>\n",
                 argv[0]);
    return 2;
  }
  STEPControl_Reader aReader;
  if (aReader.ReadFile(argv[1]) != IFSelect_RetDone || aReader.TransferRoots() == 0)
  {
    std::fprintf(stderr, "cannot read %s\n", argv[1]);
    return 1;
  }
  TopExp_Explorer aSolidIt(aReader.OneShape(), TopAbs_SOLID);
  if (!aSolidIt.More())
  {
    std::fprintf(stderr, "no solid in %s\n", argv[1]);
    return 1;
  }
  const TopoDS_Shape      aSolid = aSolidIt.Current();
  const std::vector<Hole> aHoles = findHoles(aSolid);

  if (std::strcmp(argv[2], "list") == 0)
  {
    for (std::size_t i = 0; i < aHoles.size(); ++i)
    {
      const Hole&   aH = aHoles[i];
      const gp_Pnt& aL = aH.Axis.Location();
      const gp_Dir& aD = aH.Axis.Direction();
      std::printf("hole %zu: radius %.4f, length %.4f, axis (%.4f %.4f %.4f) dir (%.4f %.4f %.4f), faces",
                  i,
                  aH.Radius,
                  aH.TMax - aH.TMin,
                  aL.X(),
                  aL.Y(),
                  aL.Z(),
                  aD.X(),
                  aD.Y(),
                  aD.Z());
      for (const int aF : aH.Faces)
      {
        std::printf(" %d", aF);
      }
      std::printf("\n");
    }
    return 0;
  }
  if (std::strcmp(argv[2], "cut") == 0 && argc == 5)
  {
    const int anIndex = std::atoi(argv[3]);
    if (anIndex < 0 || anIndex >= static_cast<int>(aHoles.size()))
    {
      std::fprintf(stderr, "no hole %d (the part has %zu)\n", anIndex, aHoles.size());
      return 2;
    }
    cutHole(aSolid, aHoles[static_cast<std::size_t>(anIndex)], anIndex, std::atof(argv[4]));
    return 0;
  }
  if (std::strcmp(argv[2], "scan") == 0 && argc == 4)
  {
    for (std::size_t i = 0; i < aHoles.size(); ++i)
    {
      cutHole(aSolid, aHoles[i], static_cast<int>(i), std::atof(argv[3]));
    }
    return 0;
  }
  std::fprintf(stderr, "unknown command\n");
  return 2;
}
