//© Ilmatieteenlaitos/Marko.
// Original 12.8.2005
//

#include "NFmiTrajectorySystem.h"
#include "NFmiSingleTrajector.h"
#include "NFmiTrajectory.h"
#include <newbase/NFmiDef.h>
#include <newbase/NFmiFastQueryInfo.h>
#include <newbase/NFmiIndividual.h>
#include <newbase/NFmiInfoData.h>
#include <newbase/NFmiLevel.h>
#include <newbase/NFmiLevelType.h>
#include <newbase/NFmiLocation.h>
#include <newbase/NFmiParameterName.h>
#include <newbase/NFmiProducerName.h>
#include <newbase/NFmiSettings.h>
#include <newbase/NFmiString.h>
#include <newbase/NFmiStringTools.h>
#include <newbase/NFmiTime.h>
#include <newbase/NFmiTimePeriod.h>
#include <newbase/NFmiValueString.h>
#include <smarttools/NFmiDataStoringHelpers.h>
#include <smarttools/NFmiInfoOrganizer.h>
#include <smarttools/NFmiProducerSystem.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>

double NFmiTrajectorySystem::itsLatestVersionNumber = 1.0;

static const NFmiMetTime gMissingTime(1900, 0, 0, 0);

#if 0
// ----------------------------------------------------------------------
/*!
 * \brief A demonstration on how trajectories can be calculated
 */
// ----------------------------------------------------------------------

static void CalcMyTrajectory(std::shared_ptr<NFmiFastQueryInfo> &theInfo)
{
    std::shared_ptr<NFmiTrajectory> trajectory(new NFmiTrajectory());
    trajectory->Producer(NFmiProducer(kFmiMTAHIRLAM, "Hirlam")); // t‰m‰ merkit‰‰n esim. XML-outputin tietoihin
//  trajectory->DataType(itsSelectedDataType); // t‰t‰ ei tarvita t‰ss‰ k‰ytˆss‰
    trajectory->LatLon(NFmiPoint(25.12, 60.36));
    trajectory->Time(NFmiMetTime()); // trajektorin aloitushetki
    trajectory->TimeStepInMinutes(10); // mink‰pituisin stepein trajektoria lasketaan, t‰m‰ on myˆs output tarkkuus
    trajectory->TimeLengthInHours(24);
    trajectory->PlumesUsed(false);
    trajectory->PlumeProbFactor(25); // prosentuaalinen h‰irint‰ kerroin (vain pluumin partikkeleille)
    trajectory->PlumeParticleCount(0); // kuinka monta partikkelia on pluumissa
    trajectory->StartLocationRangeInKM(0); // s‰de mink‰ sis‰lt‰ partikkelit alueellisesti l‰htev‰t
    trajectory->StartTimeRangeInMinutes(0); // aikahaarukka, mink‰ sis‰lt‰ partikkelit l‰htev‰t
    trajectory->PressureLevel(850); // l‰htˆpainepinta
    trajectory->StartPressureLevelRange(0); // korkeushaarukka mink‰ painepintojen sis‰lt‰ (+- haarukka) partikkelit l‰htev‰t
    trajectory->Direction(kForward); // kForward tai kBackward
    trajectory->Isentropic(false); // seuraako trajektori potentiaalil‰mpˆtilaa
//  trajectory->CalcTempBalloonTrajectories(false); // t‰t‰ ei tarvita t‰ss‰ k‰ytˆss‰
//  trajectory->TempBalloonTrajectorSettings(NFmiTempBalloonTrajectorSettings()); // t‰t‰ ei tarvita t‰ss‰ k‰ytˆss‰

    NFmiTrajectorySystem::CalculateTrajectory(trajectory, theInfo);

    std::cout << trajectory->ToXMLStr() << std::endl;
}
#endif

//_________________________________________________________ NFmiTrajectorySystem
NFmiTrajectorySystem::NFmiTrajectorySystem(NFmiInfoOrganizer* theInfoOrganizer,
                                           NFmiProducerSystem* theProducerSystem)
    : itsCurrentVersionNumber(itsLatestVersionNumber),
      itsInfoOrganizer(theInfoOrganizer),
      itsProducerSystem(theProducerSystem)
{
  if (itsProducerSystem && itsProducerSystem->ExistProducer(1))
  {
    itsSelectedProducer = itsProducerSystem->Producer(1).GetProducer();
  }
}

NFmiTrajectorySystem::~NFmiTrajectorySystem(void) = default;
void NFmiTrajectorySystem::AddTrajectory(bool fCalculateData)
{
  fTrajectoryViewTimeBagDirty = true;
  std::shared_ptr<NFmiTrajectory> tmp(std::make_shared<NFmiTrajectory>());
  SetSelectedValuesToTrajectory(tmp, true, false);

  if (fCalculateData)
    CalculateTrajectory(tmp);

  itsTrajectories.push_back(tmp);
}

namespace
{
// laskee kuinka monen aika-askeleen j‰lkeen pit‰‰ aina
// laskea pluumi trajektoreihin haluttu satunnaisuus
int CalcRandomizerStep(int theTimeStepInMinutes, int theRandomizerStepInMinutes)
{
  double value = static_cast<double>(theRandomizerStepInMinutes) / theTimeStepInMinutes;
  int randStep = round(value);
  randStep = std::max(randStep, 1);
  return randStep;
}

NFmiMetTime CalcRandStartTime(const NFmiMetTime &theStartTime,
                                     double theStartTimeRangeInMinutes,
                                     int theRoundStepInMinutes)
{
  // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
  double rangeRandValue = theStartTimeRangeInMinutes * (2.0 * rand() - RAND_MAX) /
                          RAND_MAX;  // joku reaali luku v‰lill‰ -1 ja - 1
  long usedRangeRandValue = round(rangeRandValue / theRoundStepInMinutes) * theRoundStepInMinutes;
  NFmiMetTime aTime(theStartTime);
  aTime.SetTimeStep(theRoundStepInMinutes);
  aTime.ChangeByMinutes(usedRangeRandValue);
  return aTime;
}

NFmiPoint CalcRandStartPoint(const NFmiPoint &theStartPoint,
                                    double theStartLocationRangeInKM)
{
  // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
  double rangeRandValue = theStartLocationRangeInKM * 1000 * static_cast<double>(rand()) /
                          RAND_MAX;  // joku reaali luku v‰lill‰ 0 - 1
  double dirRandValue =
      // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
      360 * static_cast<double>(rand()) / RAND_MAX;  // joku reaali luku v‰lill‰ 0 - 1
  NFmiLocation loc(theStartPoint);
  const bool usePacificView = false;
  loc.SetLocation(dirRandValue, rangeRandValue, usePacificView);
  return loc.GetLocation();
}

double CalcRandStartPressureLevel(double theStartPressureLevel,
                                         double theStartPressureLevelRange,
                                         double theMaxPressureLevel)
{
  // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
  double rangeRandValue = theStartPressureLevelRange * (2.0 * rand() - RAND_MAX) /
                          RAND_MAX;  // joku reaali luku v‰lill‰ -1 ja 1
  double value = theStartPressureLevel + rangeRandValue;
  value = std::max<double>(value, 1);
  if (value > theMaxPressureLevel)  // ei leikata max-rajaan, vaan 'pompautetaan' takaisin hieman
    value = std::max<double>(theMaxPressureLevel - (value - theMaxPressureLevel), 1);
  return value;
}
}  // namespace

void NFmiTrajectorySystem::MakeSureThatTrajectoriesAreCalculated()
{
  auto it = itsTrajectories.begin();
  for (; it != itsTrajectories.end(); ++it)
  {
    if (!(*(*it)).Calculated())  // lasketaan trajektorit vain jos niit‰ ei ole jo laskettu
      CalculateTrajectory(*it);
  }
}

void NFmiTrajectorySystem::CalculateTrajectory(const std::shared_ptr<NFmiTrajectory>& theTrajectory)
{
  std::shared_ptr<NFmiFastQueryInfo> info = GetWantedInfo(theTrajectory);
  CalculateTrajectory(theTrajectory, info);
}

void NFmiTrajectorySystem::CalculateTrajectory(const std::shared_ptr<NFmiTrajectory>& theTrajectory,
                                               std::shared_ptr<NFmiFastQueryInfo> &theInfo)
{
  if (theInfo && theInfo->Param(kFmiWindSpeedMS) && theInfo->Param(kFmiWindDirection))
  {
    theInfo->First();
    theTrajectory->Clear();           // nollataan trajektori varmuuden vuoksi
    theTrajectory->Calculated(true);  // merkit‰‰n trajektori lasketuksi
    theTrajectory->OriginTime(theInfo->OriginTime());
    // lasketaan ensin "p‰‰" trajektory
    NFmiTempBalloonTrajectorSettings balloonTrajectorSettings(
        theTrajectory->TempBalloonTrajectorSettings());
    NFmiSingleTrajector trajector(
        theTrajectory->LatLon(), theTrajectory->Time(), theTrajectory->PressureLevel());
    CalculateSingleTrajectory(theInfo,
                              trajector,
                              theTrajectory->TimeStepInMinutes(),
                              theTrajectory->TimeLengthInHours(),
                              0,
                              0,
                              theTrajectory->Direction(),
                              theTrajectory->Isentropic(),
                              theTrajectory->CalcTempBalloonTrajectories(),
                              balloonTrajectorSettings);
    theTrajectory->MainTrajector(trajector);

    if (theTrajectory->PlumesUsed())
    {  // lasketaan halutut pluumi tarjektorit myˆs
      int trajCount = theTrajectory->PlumeParticleCount();
      int randStep = CalcRandomizerStep(theTrajectory->TimeStepInMinutes(), 30);
      double randFactor = theTrajectory->PlumeProbFactor();
      NFmiMetTime startTime(theTrajectory->Time());
      NFmiMetTime usedTime(startTime);
      NFmiPoint startPoint(theTrajectory->LatLon());
      NFmiPoint usedPoint(startPoint);
      double startPressureLevel = theTrajectory->PressureLevel();
      double usedPressureLevel = startPressureLevel;
      for (int i = 0; i < trajCount; i++)
      {
        if (theTrajectory->StartLocationRangeInKM())
          usedPoint = ::CalcRandStartPoint(startPoint, theTrajectory->StartLocationRangeInKM());
        if (theTrajectory->StartTimeRangeInMinutes())
          usedTime = ::CalcRandStartTime(startTime, theTrajectory->StartTimeRangeInMinutes(), 10);
        if (theTrajectory->StartPressureLevelRange())
          usedPressureLevel = ::CalcRandStartPressureLevel(
              startPressureLevel, theTrajectory->StartPressureLevelRange(), 1000);
        std::shared_ptr<NFmiSingleTrajector> aTrajector(
            new NFmiSingleTrajector(usedPoint, usedTime, usedPressureLevel));
        CalculateSingleTrajectory(theInfo,
                                  *(aTrajector.get()),
                                  theTrajectory->TimeStepInMinutes(),
                                  theTrajectory->TimeLengthInHours(),
                                  randFactor,
                                  randStep,
                                  theTrajectory->Direction(),
                                  theTrajectory->Isentropic(),
                                  theTrajectory->CalcTempBalloonTrajectories(),
                                  balloonTrajectorSettings);
        theTrajectory->AddPlumeTrajector(aTrajector);
      }
    }
  }
}

namespace
{
// Oletus: value ei ole kFloatMissing!
// Laskee annetusta WS:st‰ halutun suuruisen +- muutoksen.
// Lis‰ksi varmistaa ettei ole negatiivinen nopeus.
// randFactor on satunnaisuuden suurin vaihtelu arvo verrattuna annettuun WS:‰‰n.
double RandomizeWSValue(double WS, double randFactor)
{
  // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
  double randValue = (2.0 * rand() - RAND_MAX) / RAND_MAX;  // joku reaali luku v‰lill‰ -1 - 1
  double modifyValue =
      WS * randValue * randFactor * 0.01;  // muutetaan luku oikeaksi muutos arvoksi
  return modifyValue;
}

double WDAdd(double WD, double changeValue, double maxValue)
{
  double result = WD + changeValue;
  if (result < 0)
    result += maxValue;
  if (result > maxValue)
    result = ::fmod(result, maxValue);
  return result;
}

// Oletus: value ei ole kFloatMissing!
// Laskee annetusta WS:st‰ halutun suuruisen +- muutoksen.
// Lis‰ksi varmistaa ettei ole negatiivinen nopeus.
// randFactor on satunnaisuuden suurin vaihtelu arvo verrattuna annettuun WS:‰‰n.
double RandomizeWDValue(double randFactor, double maxValue)
{
  // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
  double randValue = (2.0 * rand() - RAND_MAX) / RAND_MAX;
  // min/max muutos on 1/3 osa maxValuesta
  double modifyValue = maxValue * 0.33 * randValue * randFactor *
                       0.01;  // muutetaan luku oikeaksi muutos arvoksi ottaen huomioon max arvo
  return modifyValue;
}

double RandomizewValue(double w, double randFactor)
{
  // NOLINTNEXTLINE(cert-msc50-cpp): rand() is not used for security here
  double randValue = (2.0 * rand() - RAND_MAX) / RAND_MAX;  // joku reaali luku v‰lill‰ -1 - 1
  double modifyValue = w * randValue * randFactor * 0.01;  // muutetaan luku oikeaksi muutos arvoksi
  return modifyValue;
}

// Balloon calculations always start from the ground: add the ground point to the trajectory
void StartBalloonFromGround(const std::shared_ptr<NFmiFastQueryInfo> &theInfo,
                            const NFmiPoint &currentLatLon,
                            const NFmiMetTime &currentTime,
                            unsigned long pressureParamIndex,
                            unsigned long groundLevelIndex,
                            NFmiSingleTrajector &theTrajector,
                            double &currentPressure,
                            double &heightValue)
{
  theInfo->ParamIndex(pressureParamIndex);
  theInfo->LevelIndex(groundLevelIndex);
  currentPressure = theInfo->InterpolatedValue(currentLatLon, currentTime);
  theInfo->ParamIndex(theInfo->HeightParamIndex());
  heightValue = theInfo->InterpolatedValue(currentLatLon, currentTime);
  theTrajector.AddPoint(
      theTrajector.StartLatLon(),
      static_cast<float>(currentPressure),
      static_cast<float>(heightValue));  // 1. piste pit‰‰ lis‰t‰ erikseen listaan
}

// Read wind speed, direction and vertical velocity at the current point.
// Returns false if the trajectory calculation should be stopped.
bool ReadWindValues(const std::shared_ptr<NFmiFastQueryInfo> &theInfo,
                    bool status1,
                    bool status2,
                    bool status3,
                    double xInd,
                    double yInd,
                    double tInd,
                    double pInd,
                    FmiParameterName usedWParam,
                    bool fIsentropic,
                    int index,
                    unsigned long tpotParamIndex,
                    NFmiSingleTrajector &theTrajector,
                    double &WS,
                    double &WD,
                    double &w,
                    double &isentropicTpotValue)
{
  if (status1 && status2 && status3)
  {
    theInfo->Param(kFmiWindSpeedMS);
    WS = theInfo->FastPressureLevelValue(xInd, yInd, tInd, pInd);
    theInfo->Param(kFmiWindDirection);
    WD = theInfo->FastPressureLevelValue(xInd, yInd, tInd, pInd);
    theInfo->Param(usedWParam);
    w = theInfo->FastPressureLevelValue(xInd, yInd, tInd, pInd);
    if (fIsentropic && index == 0)
    {
      theInfo->ParamIndex(tpotParamIndex);
      isentropicTpotValue = theInfo->FastPressureLevelValue(xInd, yInd, tInd, pInd);
      if (isentropicTpotValue == kFloatMissing)
        return false;
      theTrajector.IsentropicTpotValue(isentropicTpotValue);
    }
    return true;
  }
  // Outside the vertical range of the data: the values of the previous step must not be reused.
  // MakeGroundAdjustment then either uses the ground values or ends the trajectory.
  WS = kFloatMissing;
  WD = kFloatMissing;
  w = kFloatMissing;
  return status1 && status2;
}

// Step the time forward or backward by one time step. NextMetTime and PreviousMetTime are not
// used, since they go to the next multiple of the time step counted from midnight: a step
// that does not divide 24 hours would be cut short at every midnight.
void StepTime(NFmiMetTime &theTime, bool forwardDir, int theTimeStepInMinutes)
{
  theTime.ChangeByMinutes(forwardDir ? theTimeStepInMinutes : -theTimeStepInMinutes);
}

// Test whether the simulation end time has not yet been reached
bool IsBeforeEndTime(const NFmiMetTime &theTime, const NFmiMetTime &theEndTime, bool forwardDir)
{
  return forwardDir ? (theTime < theEndTime) : (theTime > theEndTime);
}
}  // namespace

// Oletus: theInfo on jo tarkistettu.
void NFmiTrajectorySystem::CalculateSingleTrajectory(
    std::shared_ptr<NFmiFastQueryInfo> &theInfo,
    NFmiSingleTrajector &theTrajector,
    int theTimeStepInMinutes,
    int theTimeLengthInHours,
    double theRandFactor,
    int theRandStep,
    FmiDirection theDirection,
    bool fIsentropic,
    bool fCalcBalloonTrajectory,
    NFmiTempBalloonTrajectorSettings &theTempBalloonTrajectorSettings)
{
  if (theInfo->SizeLevels() > 1)
    CalculateSingle3DTrajectory(theInfo,
                                theTrajector,
                                theTimeStepInMinutes,
                                theTimeLengthInHours,
                                theRandFactor,
                                theRandStep,
                                theDirection,
                                fIsentropic,
                                fCalcBalloonTrajectory,
                                theTempBalloonTrajectorSettings);
  else
  {
    bool forwardDir = (theDirection == kForward);
    theTrajector.AddPoint(theTrajector.StartLatLon());  // 1. piste pit‰‰ lis‰t‰ erikseen listaan
    NFmiLocation currentLoc(theTrajector.StartLatLon());
    NFmiLocation nextLoc;
    NFmiMetTime startTime(theTrajector.StartTime());
    NFmiMetTime currentTime(startTime);
    currentTime.SetTimeStep(theTimeStepInMinutes, false);  // from the own start time
    NFmiMetTime endTime(startTime);
    endTime.ChangeByHours(forwardDir ? theTimeLengthInHours : -theTimeLengthInHours);
    double WS = kFloatMissing;
    double WSdiff = 0;
    double WD = kFloatMissing;
    double WDdiff = 0;
    int index = 0;
    for (; ::IsBeforeEndTime(currentTime, endTime, forwardDir);
         ::StepTime(currentTime, forwardDir, theTimeStepInMinutes))
    {
      theInfo->Param(kFmiWindSpeedMS);
      WS = theInfo->InterpolatedValue(currentLoc.GetLocation(), currentTime);
      theInfo->Param(kFmiWindDirection);
      WD = theInfo->InterpolatedValue(currentLoc.GetLocation(), currentTime);
      if (WS == kFloatMissing || WD == kFloatMissing)
        break;
      if (theRandStep && (index % theRandStep) == 0)
      {
        WSdiff = RandomizeWSValue(WS, theRandFactor);
        WDdiff = RandomizeWDValue(theRandFactor, 360);
      }
      WS = ::fabs(WS + WSdiff);  // fabs = varmistetaan ett‰ lopullinen nopeus aina positiivinen
      WD = ::WDAdd(WD, WDdiff, 360);
      double dist = WS * theTimeStepInMinutes * 60;  // saadaan kuljettu matka metrein‰
      double dir = ::fmod(WD + 180, 360);
      if (!forwardDir)
        dir = ::fmod(WD, 360);  // backwardissa k‰‰nnet‰‰n tuuli 180 astetta
      const bool usePacificView = false;
      nextLoc = currentLoc.GetLocation(dir, dist, usePacificView);
      theTrajector.AddPoint(nextLoc.GetLocation());
      currentLoc = nextLoc;
      index++;
    }
  }
}

namespace
{
bool IsInfoHybridData(const std::shared_ptr<NFmiFastQueryInfo>& theInfo)
{
  if (theInfo->SizeLevels() > 1)
  {
    theInfo->FirstLevel();
    if (theInfo->Level()->LevelType() == kFmiHybridLevel)
      return true;
  }
  return false;
}

unsigned long GetInfoGroundLevelIndex(const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                                             bool hybridData)
{
  auto groundLevelIndex = static_cast<unsigned long>(-1);
  if (hybridData)
  {
    if (theInfo->PressureValueAvailable())
    {
      if (!theInfo->PressureParamIsRising())
        groundLevelIndex = 0;
      else
        groundLevelIndex = theInfo->SizeLevels() - 1;
    }
  }
  else
  {  // muuten painepinta dataa
    if (theInfo->PressureLevelDataAvailable())
    {
      if (!theInfo->PressureParamIsRising())
        groundLevelIndex = 0;
      else
        groundLevelIndex = theInfo->SizeLevels() - 1;
    }
  }
  return groundLevelIndex;
}

unsigned long GetInfoTopLevelIndex(const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                                          bool hybridData)
{
  auto topLevelIndex = static_cast<unsigned long>(-1);
  if (hybridData)
  {
    if (theInfo->PressureValueAvailable())
    {
      if (theInfo->PressureParamIsRising())
        topLevelIndex = 0;
      else
        topLevelIndex = theInfo->SizeLevels() - 1;
    }
  }
  else
  {  // muuten painepinta dataa
    if (theInfo->PressureLevelDataAvailable())
    {
      if (theInfo->PressureParamIsRising())
        topLevelIndex = 0;
      else
        topLevelIndex = theInfo->SizeLevels() - 1;
    }
  }
  return topLevelIndex;
}

FmiParameterName GetInfoUsedVerticalVelotityParam(
    const std::shared_ptr<NFmiFastQueryInfo>& theInfo)
{
  FmiParameterName usedWParam = kFmiBadParameter;
  if (theInfo->Param(kFmiVelocityPotential))
    usedWParam = kFmiVelocityPotential;
  else if (theInfo->Param(kFmiVerticalVelocityMMS))
    usedWParam = kFmiVerticalVelocityMMS;
  return usedWParam;
}
}  // namespace

void NFmiTrajectorySystem::Make3DRandomizing(double &WS,
                                             double &WD,
                                             double &w,
                                             int theRandStep,
                                             int theCounter,
                                             double theRandomFactor,
                                             NFmiSingleTrajector &theTrajector)
{
  if (theRandStep && (theCounter % theRandStep) == 0)
  {  // halutuin v‰liajoin lasketaan satunnaisuus 'korjaus' luvut joilla rukataan currentteja
     // suuntia ja nopeuksia aina
    // eli ei lasketa satunnais lukuja joka aika askeleella ett‰ ei tule hirveet‰ syherˆ‰, vaan aina
    // tietyin v‰liajoin
    double WSdiff = RandomizeWSValue(WS, theRandomFactor);
    double WDdiff = RandomizeWDValue(theRandomFactor, 360);
    double wdiff = RandomizewValue(w, theRandomFactor);
    theTrajector.SetRandomValues(WDdiff, WSdiff, wdiff);
  }
  WS = ::fabs(
      WS +
      theTrajector.RandWSdiff());  // fabs = varmistetaan ett‰ lopullinen nopeus aina positiivinen
  WD = ::WDAdd(WD, theTrajector.RandWDdiff(), 360);
  w += theTrajector.Randwdiff();
}

namespace
{
bool MakeGroundAdjustment(double &WS,
                                 double &WD,
                                 double &w,
                                 double &P,
                                 const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                                 double xInd,
                                 double yInd,
                                 double tInd,
                                 unsigned long theLevelIndex,
                                 bool isHybridData,
                                 FmiParameterName theUsedWParam)
{
  if (WS == kFloatMissing || WD == kFloatMissing || w == kFloatMissing)
  {  // jos joku n‰ist‰ puuttuvaa, voi olla ett‰ ollaan menty maan "sis‰‰n" ja pit‰‰ laskea pinta
     // arvot
    double limitPressure = isHybridData ? 600 : 900;  // hybridi, 600 mb onko esim. Alpit 500 mb
                                                      // asti?!?!, painepinta datalle lasketaan data
                                                      // 1000mb:en joka tapauksessa
    if (P > limitPressure)
    {  // jos ollaan tarpeeksi l‰hell‰ maanpintaa (hybridi datan ollessa kyseess‰)

      theInfo->Param(kFmiPressure);
      float groundP = theInfo->FastPressureLevelValue(xInd, yInd, tInd, theLevelIndex);
      theInfo->Param(kFmiWindSpeedMS);
      float groundWS = theInfo->FastPressureLevelValue(xInd, yInd, tInd, theLevelIndex);
      theInfo->Param(kFmiWindDirection);
      float groundWD = theInfo->FastPressureLevelValue(xInd, yInd, tInd, theLevelIndex);
      theInfo->Param(theUsedWParam);
      float groundw = theInfo->FastPressureLevelValue(xInd, yInd, tInd, theLevelIndex);

      if (groundP == kFloatMissing || groundWS == kFloatMissing || groundWD == kFloatMissing ||
          groundw == kFloatMissing)
        return false;  // eli nyt on data loppunut joko ajallisesti, alueellisesti tai
                       // korkeudellisesti
      P = groundP;
      WS = groundWS;
      WD = groundWD;
      w = groundw;
    }
    else  // ollaan liian korkealla ett‰ haluttaisiin laskea maanpinta arvoja
      return false;
  }
  return true;
}

NFmiLocation CalcNewLocation(const NFmiLocation &theCurrentLocation,
                                    double WS,
                                    double WD,
                                    int theTimeStepInMinutes,
                                    bool isForwardDir)
{
  double dist = WS * theTimeStepInMinutes * 60;  // saadaan kuljettu matka metrein‰
  double dir = ::fmod(isForwardDir ? (WD + 180) : WD,
                      360);  // jos backward trajectory pit‰‰ k‰‰nt‰‰ virtaus suunta 180 asteella
  const bool usePacificView = false;
  return theCurrentLocation.GetLocation(dir, dist, usePacificView);
}

double CalcNewPressureLevel(const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                                   double theCurrentPressure,
                                   double w,
                                   double xInd,
                                   double yInd,
                                   double tInd,
                                   unsigned long theGroundLevelIndex,
                                   bool isForwardDir,
                                   int theTimeStepInMinutes,
                                   bool hybridData)
{
  // paine muutos lasku (w on mm/s, josta saa muutettua hPa/s jakamalla -9300:lla (kysy Viljolta))
  double deltaP = w / (isForwardDir ? -9300.0 : 9300.0) * theTimeStepInMinutes *
                  60;  // jos backward trajectory pit‰‰ k‰‰nt‰‰ virtaus suunta vertikaali suunnassa
  double maxP = 1000;
  if (hybridData)
  {  // pyydet‰‰n maanpinta levelin paine maanpinta arvoksi
    theInfo->Param(kFmiPressure);
    maxP = theInfo->FastPressureLevelValue(xInd, yInd, tInd, theGroundLevelIndex);
  }

  double nextPressure = kFloatMissing;
  // laitetaan saatu paine maanpinnan ja 1 hPa:n v‰liin
  nextPressure = FmiMin(maxP, theCurrentPressure + deltaP);

  return nextPressure;
}

double CalcNewPressureLevelWithBalloon(
    const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
    const NFmiPoint &theLatlon,
    const NFmiMetTime &theTime,
    double theCurrentPressure,
    unsigned long thePressureParamIndex,
    double xInd,
    double yInd,
    double tInd,
    double pInd,
    unsigned long theGroundLevelIndex,
    unsigned long /* theTopLevelIndex */,
    bool isForwardDir,
    int theTimeStepInMinutes,
    bool hybridData,
    NFmiTempBalloonTrajectorSettings &theTempBalloonTrajectorSettings)
{
  theInfo->ParamIndex(theInfo->HeightParamIndex());
  double Z = theInfo->FastPressureLevelValue(xInd, yInd, tInd, pInd);
  double deltaP = theTempBalloonTrajectorSettings.CalcDeltaP(theInfo,
                                                             theLatlon,
                                                             theTime,
                                                             theCurrentPressure,
                                                             thePressureParamIndex,
                                                             Z,
                                                             theTimeStepInMinutes,
                                                             theGroundLevelIndex);
  if (!isForwardDir)
    deltaP = -deltaP;
  double maxP = 1000;
  if (hybridData)
  {  // pyydet‰‰n maanpinta levelin paine maanpinta arvoksi

    theInfo->LevelIndex(theGroundLevelIndex);
    theInfo->ParamIndex(thePressureParamIndex);
    maxP = theInfo->InterpolatedValue(theLatlon, theTime);
  }

  double nextPressure = kFloatMissing;
  // laitetaan saatu paine maanpinnan ja 1 hPa:n v‰liin
  nextPressure = theCurrentPressure + deltaP;

  if (nextPressure > maxP || nextPressure < 1)
    return kFloatMissing;
  return nextPressure;
}

// onko value limittien v‰liss‰. limitit voivat olla miss‰ j‰rjestyksess‰ tahansa ja
// ne voivat olla puuttuvia, jolloin palautetaan false
// Oletus: value ei voi olla puuttuva.
bool IsValueBetween(double value, double limit1, double limit2)
{
  if (limit1 == kFloatMissing || limit2 == kFloatMissing)
    return false;
  if (limit1 >= value && value >= limit2)
    return true;
  if (limit2 >= value && value >= limit1)
    return true;
  return false;
}

// kun tiedet‰‰n lineaarinen arvo ja halutaan laskea sit‰ vastaava logaritmisen P:n arvo
double CalcLogPFromLinearValues(double v1, double v2, double v, double p1, double p2)
{
  double w = (v - v1) / (v2 - v1);
  double p = ::exp(w * (::log(p2) - ::log(p1)) + ::log(p1));
  return p;
}

// palauttaa kurrenttiin leveliin paine arvon haluttuun kohtaan ja aikaan
double GetPressureValue(const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                               double xInd,
                               double yInd,
                               double tInd,
                               double pInd,
                               bool hybridData,
                               unsigned long thePressureParamIndex)
{
  if (hybridData)
  {
    unsigned long oldParamIndex = theInfo->ParamIndex();
    theInfo->ParamIndex(thePressureParamIndex);
    double p = theInfo->FastPressureLevelValue(xInd, yInd, tInd, pInd);
    theInfo->ParamIndex(oldParamIndex);
    return p;
  }
  else  // muuten oletetaan ett‰ kyseess‰ on painepinta dataa
    return theInfo->Level()->LevelValue();
}

// Oletus: theWantedTpot ei voi olla puuttuva.
double CalcNewPressureLevelIsentropically(const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                                                 const NFmiLocation &theLoc,
                                                 const NFmiMetTime &theTime,
                                                 double theWantedTpot,
                                                 unsigned long theTpotParamIndex,
                                                 unsigned long thePressureParamIndex,
                                                 double theStartPSearchIndex,
                                                 bool hybridData)
{
  double xInd = 0;
  double yInd = 0;
  double tInd = 0;
  bool status1 = theInfo->GetLocationIndex(theLoc.GetLocation(), xInd, yInd);
  bool status2 = theInfo->GetTimeIndex(theTime, tInd);
  if (!status1 || !status2)
    return kFloatMissing;
  theInfo->ParamIndex(theTpotParamIndex);
  auto levelIndex1 = static_cast<unsigned long>(theStartPSearchIndex);
  bool isPIndexInBetween = theInfo->SizeLevels() > levelIndex1 + 1;
  levelIndex1 = isPIndexInBetween ? levelIndex1 : levelIndex1 - 1;
  unsigned long levelIndex2 = isPIndexInBetween ? levelIndex1 + 1 : levelIndex1;
  double value1 = theInfo->FastPressureLevelValue(xInd, yInd, tInd, levelIndex1);
  double P1 =
      GetPressureValue(theInfo, xInd, yInd, tInd, levelIndex1, hybridData, thePressureParamIndex);
  double value2 = theInfo->FastPressureLevelValue(xInd, yInd, tInd, levelIndex2);
  double P2 =
      GetPressureValue(theInfo, xInd, yInd, tInd, levelIndex2, hybridData, thePressureParamIndex);
  double nextPressure = kFloatMissing;
  if (IsValueBetween(theWantedTpot, value1, value2))
    nextPressure = ::CalcLogPFromLinearValues(value1, value2, theWantedTpot, P1, P2);
  else
  {  // etsit‰‰n leveli‰ mist‰ haluttu tpot lˆytyy
    bool valueRisingInLevels = value2 > value1;
    bool firstDirectionUp = (valueRisingInLevels && (theWantedTpot > value1));
    unsigned long startLevel =
        levelIndex1;  // otetaan muistiin aloitus kerros, jos pit‰‰ etsi‰ toisesta suunnasta
    double startP = P1;
    double startValue = value1;
    for (bool more = true; more; more = levelIndex2 > 0 && levelIndex2 < theInfo->SizeLevels() - 1)
    {
      // the search must not leave the levels of the data
      if (firstDirectionUp ? (levelIndex2 + 1 >= theInfo->SizeLevels()) : (levelIndex2 == 0))
        break;
      value1 = value2;
      P1 = P2;
      levelIndex2 = (firstDirectionUp) ? levelIndex2 + 1 : levelIndex2 - 1;
      value2 = theInfo->FastPressureLevelValue(xInd, yInd, tInd, levelIndex2);
      P2 = GetPressureValue(
          theInfo, xInd, yInd, tInd, levelIndex2, hybridData, thePressureParamIndex);
      if (IsValueBetween(theWantedTpot, value1, value2))
      {
        nextPressure = ::CalcLogPFromLinearValues(value1, value2, theWantedTpot, P1, P2);
        return nextPressure;
      }
    }

    // jos ei lˆytynyt toisesta suunnasta, kokeillaan toista suuntaa
    levelIndex2 = startLevel;
    P2 = startP;
    value2 = startValue;
    for (bool more = true; more; more = levelIndex2 > 0 && levelIndex2 < theInfo->SizeLevels() - 1)
    {
      if (firstDirectionUp ? (levelIndex2 == 0) : (levelIndex2 + 1 >= theInfo->SizeLevels()))
        break;
      value1 = value2;
      P1 = P2;
      levelIndex2 = (firstDirectionUp) ? levelIndex2 - 1
                                       : levelIndex2 + 1;  // t‰ss‰ piti k‰‰nt‰‰ level laskuria!
      value2 = theInfo->FastPressureLevelValue(xInd, yInd, tInd, levelIndex2);
      P2 = GetPressureValue(
          theInfo, xInd, yInd, tInd, levelIndex2, hybridData, thePressureParamIndex);
      if (IsValueBetween(theWantedTpot, value1, value2))
      {
        nextPressure = ::CalcLogPFromLinearValues(value1, value2, theWantedTpot, P1, P2);
        return nextPressure;
      }
    }
  }

  return nextPressure;
}

// katsoo onko annettu paine currentPressure alle hybridi-datan pinnan
// jos on, laskee uuden paineen maanpinnalle ja sijoittaa arvon currentPressure
// parametriin, muuten ei tee mit‰‰n.
void CalcStartingPointGroundAdjustment(NFmiFastQueryInfo &theInfo,
                                              const NFmiPoint &theLatlon,
                                              const NFmiMetTime &theTime,
                                              unsigned long groundLevelIndex,
                                              bool hybridData,
                                              double &currentPressure,
                                              double &theHeightValue)
{
  if (currentPressure != kFloatMissing && hybridData && theInfo.LevelIndex(groundLevelIndex))
  {
    if (theInfo.Param(kFmiPressure))
    {
      theInfo.ParamIndex(theInfo.PressureParamIndex());
      double groundPressure = theInfo.InterpolatedValue(theLatlon, theTime);
      if (groundPressure != kFloatMissing && currentPressure > groundPressure)
      {
        currentPressure = groundPressure;
        theInfo.ParamIndex(theInfo.HeightParamIndex());
        theHeightValue = theInfo.InterpolatedValue(theLatlon, theTime);
      }
    }
  }
}

float GetHeightValueForNewPressure(const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
                                          const NFmiPoint &theLatlon,
                                          const NFmiMetTime &theTime,
                                          double thePressure,
                                          unsigned long theGroundLevelIndex)
{
  theInfo->ParamIndex(theInfo->HeightParamIndex());
  float heightValue =
      theInfo->PressureLevelValue(static_cast<float>(thePressure), theLatlon, theTime);
  if (heightValue == kFloatMissing)
  {  // kokeillaan lˆytyykˆ sitten pinta arvoa, jos paineen avulla haettu meni esim. tarkkuus
     // ongelman takia juuri alle alimman kerroksen
    theInfo->LevelIndex(theGroundLevelIndex);
    heightValue = theInfo->InterpolatedValue(theLatlon, theTime);
  }
  return heightValue;
}
}  // namespace

// Oletus: theInfo on jo tarkistettu.
// theConstantW [m/s]
void NFmiTrajectorySystem::CalculateSingle3DTrajectory(
    const std::shared_ptr<NFmiFastQueryInfo>& theInfo,
    NFmiSingleTrajector &theTrajector,
    int theTimeStepInMinutes,
    int theTimeLengthInHours,
    double theRandFactor,
    int theRandStep,
    FmiDirection theDirection,
    bool fIsentropic,
    bool fCalcBalloonTrajectory,
    NFmiTempBalloonTrajectorSettings &theTempBalloonTrajectorSettings)
{
  // jos hybrid dataa, voidaan maanpinta laskea alimman painepinnan paineen avulla
  // jos ei, eli painepinta dataa, pidet‰‰n 1000 hPa:ta maanpintana
  bool hybridData = IsInfoHybridData(theInfo);
  unsigned long groundLevelIndex = ::GetInfoGroundLevelIndex(theInfo, hybridData);
  unsigned long topLevelIndex = ::GetInfoTopLevelIndex(theInfo, hybridData);
  bool forwardDir = (theDirection == kForward);

  if (fIsentropic && (!theInfo->Param(kFmiPotentialTemperature)))
    return;  // haluttiin isentrooppista trajektoria, mutta datassa ei ole pot-T:t‰ ei jatketa
  if (fIsentropic && fCalcBalloonTrajectory)
    return;  // haluttiin isentrooppista trajektoria ja samalla luotauspallo juttua, ei toimi!
  unsigned long tpotParamIndex = theInfo->ParamIndex();
  if (hybridData && (fIsentropic || fCalcBalloonTrajectory) && (!theInfo->Param(kFmiPressure)))
    return;  // haluttiin isentrooppista trajektoria, oli hybridi-dataa mutta datassa ei ole
             // paineparametria ei jatketa
  unsigned long pressureParamIndex = theInfo->ParamIndex();

  FmiParameterName usedWParam = GetInfoUsedVerticalVelotityParam(theInfo);
  if (usedWParam == kFmiBadParameter)
    return;  // ei ole vertikaalinopeus parametria, ei voi jatkaa

  double currentPressure = theTrajector.StartPressureLevel();
  NFmiLocation currentLoc(theTrajector.StartLatLon());
  NFmiMetTime startTime(theTrajector.StartTime());
  theInfo->ParamIndex(theInfo->HeightParamIndex());
  double heightValue = theInfo->PressureLevelValue(
      static_cast<float>(currentPressure), currentLoc.GetLocation(), startTime);
  double nextPressure = kFloatMissing;
  if (!fCalcBalloonTrajectory)
  {
    // aloituspisteen paine pit‰‰ fiksata jos kyse hybridi datasta ja aloitus piste on alempana kuin
    // datan alin mallipinta
    ::CalcStartingPointGroundAdjustment(*theInfo,
                                        theTrajector.StartLatLon(),
                                        theTrajector.StartTime(),
                                        groundLevelIndex,
                                        hybridData,
                                        currentPressure,
                                        heightValue);
    theTrajector.AddPoint(
        theTrajector.StartLatLon(),
        static_cast<float>(currentPressure),
        static_cast<float>(heightValue));  // 1. piste pit‰‰ lis‰t‰ erikseen listaan
  }
  NFmiLocation nextLoc;
  NFmiMetTime currentTime(startTime);
  currentTime.SetTimeStep(theTimeStepInMinutes, false);  // from the own start time
  NFmiMetTime endTime(startTime);
  endTime.ChangeByHours(forwardDir ? theTimeLengthInHours : -theTimeLengthInHours);
  double WS = kFloatMissing;
  double WD = kFloatMissing;
  double w = kFloatMissing;
  double isentropicTpotValue =
      kFloatMissing;  // jos isentrooppi trajektori, pysyt‰‰n t‰ll‰ potentiaali tasolla
  int index = 0;
  double xInd = 0;
  double yInd = 0;
  double tInd = 0;
  double pInd = 0;
  NFmiPoint currentLatLon;
  theTempBalloonTrajectorSettings.Reset();

  while (::IsBeforeEndTime(currentTime, endTime, forwardDir))
  {
    currentLatLon = currentLoc.GetLocation();
    bool status1 = theInfo->GetLocationIndex(currentLatLon, xInd, yInd);
    bool status2 = theInfo->GetTimeIndex(currentTime, tInd);

    if (fCalcBalloonTrajectory && status1 && status2 &&
        theTempBalloonTrajectorSettings.State() == kBase)
    {
      // pallo laskuissa aloitetaan aina pinnalta
      ::StartBalloonFromGround(theInfo,
                               currentLatLon,
                               currentTime,
                               pressureParamIndex,
                               groundLevelIndex,
                               theTrajector,
                               currentPressure,
                               heightValue);
    }
    bool status3 = theInfo->GetLevelIndex(currentLatLon, currentTime, currentPressure, pInd);
    // The trajectory ends on the top level of descending pressure level data
    if (status3 && theInfo->PressureLevelDataAvailable() && !theInfo->PressureParamIsRising() &&
        pInd >= theInfo->SizeLevels() - 1)
      status3 = false;
    if (!::ReadWindValues(theInfo,
                          status1,
                          status2,
                          status3,
                          xInd,
                          yInd,
                          tInd,
                          pInd,
                          usedWParam,
                          fIsentropic,
                          index,
                          tpotParamIndex,
                          theTrajector,
                          WS,
                          WD,
                          w,
                          isentropicTpotValue))
      break;

    if (!::MakeGroundAdjustment(WS,
                                WD,
                                w,
                                currentPressure,
                                theInfo,
                                xInd,
                                yInd,
                                tInd,
                                groundLevelIndex,
                                hybridData,
                                usedWParam))
      break;
    NFmiTrajectorySystem::Make3DRandomizing(
        WS, WD, w, theRandStep, index, theRandFactor, theTrajector);
    nextLoc = ::CalcNewLocation(currentLoc, WS, WD, theTimeStepInMinutes, forwardDir);

    // isentrooppi laskuja varten pit‰‰ laskea seuraava aika
    ::StepTime(currentTime, forwardDir, theTimeStepInMinutes);
    if (fIsentropic)
      nextPressure = ::CalcNewPressureLevelIsentropically(theInfo,
                                                          nextLoc,
                                                          currentTime,
                                                          isentropicTpotValue,
                                                          tpotParamIndex,
                                                          pressureParamIndex,
                                                          pInd,
                                                          hybridData);
    else if (fCalcBalloonTrajectory)
      nextPressure = ::CalcNewPressureLevelWithBalloon(theInfo,
                                                       nextLoc.GetLocation(),
                                                       currentTime,
                                                       currentPressure,
                                                       pressureParamIndex,
                                                       xInd,
                                                       yInd,
                                                       tInd,
                                                       pInd,
                                                       groundLevelIndex,
                                                       topLevelIndex,
                                                       forwardDir,
                                                       theTimeStepInMinutes,
                                                       hybridData,
                                                       theTempBalloonTrajectorSettings);
    else
      nextPressure = ::CalcNewPressureLevel(theInfo,
                                            currentPressure,
                                            w,
                                            xInd,
                                            yInd,
                                            tInd,
                                            groundLevelIndex,
                                            forwardDir,
                                            theTimeStepInMinutes,
                                            hybridData);
    if (nextPressure == kFloatMissing)
      break;
    heightValue = ::GetHeightValueForNewPressure(
        theInfo, nextLoc.GetLocation(), currentTime, nextPressure, groundLevelIndex);
    theTrajector.AddPoint(
        nextLoc.GetLocation(), static_cast<float>(nextPressure), static_cast<float>(heightValue));

    currentLoc = nextLoc;
    currentPressure = nextPressure;
    index++;
  }
}

namespace
{
void SetFastInfoToZero(std::shared_ptr<NFmiFastQueryInfo> &theOwnerInfo)
{
  theOwnerInfo = std::shared_ptr<NFmiFastQueryInfo>(static_cast<NFmiFastQueryInfo*>(nullptr));
}
}  // namespace

std::shared_ptr<NFmiFastQueryInfo> NFmiTrajectorySystem::GetWantedInfo(
    const std::shared_ptr<NFmiTrajectory>& theTrajectory)
{
  NFmiInfoData::Type dataType = NFmiInfoData::kViewable;
  if (theTrajectory->DataType() == 2)
    dataType = NFmiInfoData::kHybridData;
  else if (theTrajectory->DataType() == 3)
    dataType = NFmiInfoData::kTrajectoryHistoryData;
  bool useGroundData = false;
  if (theTrajectory->DataType() == 0)
    useGroundData = true;
  std::shared_ptr<NFmiFastQueryInfo> tmp =
      itsInfoOrganizer->FindInfo(dataType, theTrajectory->Producer(), useGroundData);
  if (tmp == nullptr && theTrajectory->Producer().GetIdent() == kFmiMETEOR)
  {  // Jos ei lˆytynyt infoa ja jos editoitu oli valittu dataksi
     // pit‰‰ etsi‰ editoitavasta datasta.
    // T‰m‰ palauttaa mink‰ tahansa editoitavan datan eik‰ tarkastele tyyppeja tai leveleit‰!!
    tmp = itsInfoOrganizer->FindInfo(
        NFmiInfoData::kEditable, theTrajectory->Producer(), useGroundData);
    if (tmp)
    {
      if (useGroundData)
      {
        if (tmp->SizeLevels() > 1)
          ::SetFastInfoToZero(tmp);
      }
      else
      {
        tmp->FirstLevel();
        FmiLevelType lType = tmp->Level()->LevelType();
        if (dataType == NFmiInfoData::kHybridData && lType != kFmiHybridLevel)
          ::SetFastInfoToZero(tmp);
        else if (dataType == NFmiInfoData::kViewable && lType != kFmiPressureLevel)
          ::SetFastInfoToZero(tmp);
        else if (dataType == NFmiInfoData::kTrajectoryHistoryData)
          ::SetFastInfoToZero(tmp);  // editoirdusta datasta ei saa t‰t‰
      }
    }
  }
  return tmp;
}

void NFmiTrajectorySystem::ClearTrajectories()
{
  fTrajectoryViewTimeBagDirty = true;
  itsTrajectories.clear();
}

namespace
{
// pit‰‰ p‰‰tell‰ tuottaja id:n perusteella mik‰ on halutun dadio buttonin indeksi alkaa 0
NFmiProducer GetSelectedProducer(NFmiProducerSystem &theProducerSystem,
                                              int theRadioIndex)
{
  if (theProducerSystem.Producers().size() > static_cast<size_t>(theRadioIndex))
    return theProducerSystem.Producer(theRadioIndex + 1).GetProducer();
  return theProducerSystem.Producer(1).GetProducer();  // otetaan 1. tuottaja, jos voidaan
}

void InitializeSilamStationList(NFmiSilamStationList &theStationList,
                                       const std::string &theFileName)
{
  if (theFileName.empty())  // jos ei ole annettu asetuksissa tiedoston nime‰, ei heitet‰
                            // poikkeusta. Muissa virheiss‰ (esim. tiedostoa ei lˆydy) lent‰‰ kyll‰.
    return;
  theStationList.Clear();
  theStationList.Init(theFileName);
}
}  // namespace

void NFmiTrajectorySystem::InitializeFromSettings()
{
  int model = NFmiSettings::Require<int>("MetEditor::TrajectorySystem::Model");
  itsSelectedProducer = GetSelectedProducer(*itsProducerSystem, model);
  itsSelectedDataType = NFmiSettings::Require<int>("MetEditor::TrajectorySystem::ModelType");

  fTrajectorySaveEnabled =
      NFmiSettings::Require<bool>("MetEditor::TrajectorySystem::TrajectorySaveEnabled");
  itsTrajectorySavePath =
      NFmiSettings::Require<std::string>("MetEditor::TrajectorySystem::TrajectorySavePath");
  itsTrajectorySaveFilePattern =
      NFmiSettings::Require<std::string>("MetEditor::TrajectorySystem::TrajectorySaveFilePattern");
  itsLastTrajectoryLegendStr =
      NFmiSettings::Require<std::string>("MetEditor::TrajectorySystem::LastTrajectoryLegendStr");

  auto silamPlantFileName =
      NFmiSettings::Optional<std::string>("MetEditor::TrajectorySystem::SilamPlantFile", "");
  InitializeSilamStationList(itsNuclearPlants, silamPlantFileName);
  auto silamOtherPlacesFileName =
      NFmiSettings::Optional<std::string>("MetEditor::TrajectorySystem::SilamOtherPlacesFile", "");
  InitializeSilamStationList(itsOtherPlaces, silamOtherPlacesFileName);
}

// Huom! t‰m‰ asettaa kaikki talletettavat asiat settingseihin, mutta ei tee save:a.
void NFmiTrajectorySystem::StoreSettings()
{
  int model = itsProducerSystem->FindProducerInfo(itsSelectedProducer);
  NFmiSettings::Set("MetEditor::TrajectorySystem::Model", NFmiStringTools::Convert(model - 1));
  NFmiSettings::Set("MetEditor::TrajectorySystem::ModelType",
                    NFmiStringTools::Convert(itsSelectedDataType));

  // huom! trajektori save juttuja ei ainakaan toistaiseksi talleteta takaisin
  //	fTrajectorySaveEnabled =
  // NFmiSettings::Require<bool>("MetEditor::TrajectorySystem::TrajectorySaveEnabled");
  //	itsTrajectorySavePath =
  // NFmiSettings::Require<std::string>("MetEditor::TrajectorySystem::TrajectorySavePath");
  //	itsTrajectorySaveFilePattern =
  // NFmiSettings::Require<std::string>("MetEditor::TrajectorySystem::TrajectorySaveFilePattern");
  // HUOM2: itsLastTrajectoryLegendStr ei voi tallettaa takaisin konffeihin, koska
  // NFmiSettings-systeemi ei tue monirivisi‰ arvoja asetuksilla
  //	itsLastTrajectoryLegendStr =
  // NFmiSettings::Require<std::string>("MetEditor::TrajectorySystem::LastTrajectoryLegendStr");
}

std::string NFmiTrajectorySystem::MakeCurrentTrajectorySaveFileName()
{
  NFmiMetTime currentTime(1);
  // t‰ss‰ siis rakennetaan ajan perusteella tiedosto nimi, olettaen ett‰
  // itsTrajectorySaveFilePattern
  // sis‰lt‰‰ ToStr:n mukaiset aikapatternit
  std::string fileNameWithTimeStamp =
      currentTime.ToStr(itsTrajectorySaveFilePattern, kFinnish).CharPtr();
  std::string finalFileName = itsTrajectorySavePath;
  if (!finalFileName.empty())
  {
    // jos on polku ja se ei p‰‰ty hakemiston erottimeen, lis‰t‰‰n se
    if (finalFileName[finalFileName.size() - 1] != '\\' &&
        finalFileName[finalFileName.size() - 1] != '/')
      finalFileName += kFmiDirectorySeparator;
  }
  finalFileName += fileNameWithTimeStamp;
  return finalFileName;
}

namespace
{
bool KeepLevelSettingsForTrajektories(
    std::vector<std::shared_ptr<NFmiTrajectory> > &theTrajectoryList)
{
  size_t trajectoryCount = theTrajectoryList.size();
  if (trajectoryCount > 1)
  {
    std::set<unsigned long> producers;
    std::set<double> levels;
    std::set<int> dataTypes;
    auto it = theTrajectoryList.begin();
    for (; it != theTrajectoryList.end(); ++it)
    {
      producers.insert((*it)->Producer().GetIdent());
      levels.insert((*it)->PressureLevel());
      dataTypes.insert((*it)->DataType());
    }
    if (trajectoryCount > producers.size() && levels.size() > 1)
      return true;
  }
  return false;
}
}  // namespace

// Asetetaan tietyt valitut arvot kaikille trajektoreille, mutta ei esim. mallia tai datatyyppi‰!
// Asetetaan mm. alkupiste, alkuaika jne.
void NFmiTrajectorySystem::SetSelectedValuesToAllTrajectories()
{
  fTrajectoryViewTimeBagDirty = true;
  // miten saisi t‰ll‰isen mem_fun virityksen toimimaan for_each:ille?!?!?!?
  //	std::for_each(itsTrajectories.begin(), itsTrajectories.end(),
  // std::mem_fun(&NFmiTrajectorySystem::SetSelectedValuesToTrajectory));
  bool keepLevelSettings = KeepLevelSettingsForTrajektories(itsTrajectories);
  auto it = itsTrajectories.begin();
  for (; it != itsTrajectories.end(); ++it)
  {
    SetSelectedValuesToTrajectory(
        *it, false, keepLevelSettings);  // false = tuottaja ja data tyyppi ei vaihdu
    CalculateTrajectory(*it);
  }
}

void NFmiTrajectorySystem::SetSelectedValuesToLastTrajectory()
{
  fTrajectoryViewTimeBagDirty = true;
  if (itsTrajectories.empty())
    return;
  auto it = itsTrajectories.end();
  --it;
  if (it != itsTrajectories.end())
  {
    SetSelectedValuesToTrajectory(*it, true, false);  // true= myˆs tuottaja ja data tyyppi vaihtuu
    CalculateTrajectory(*it);
  }
}

void NFmiTrajectorySystem::ReCalculateTrajectories()
{
  fTrajectoryViewTimeBagDirty = true;
  auto it = itsTrajectories.begin();
  for (; it != itsTrajectories.end(); ++it)
    CalculateTrajectory(*it);
}

void NFmiTrajectorySystem::SetSelectedValuesToTrajectory(
    const std::shared_ptr<NFmiTrajectory>& theTrajectory, bool fInitialize, bool fKeepLevelSettings)
{
  if (fInitialize)
  {  // muutamat asetukset laitetaan vain initialisointi vaiheessa
    theTrajectory->Producer(itsSelectedProducer);
    theTrajectory->DataType(itsSelectedDataType);
  }
  theTrajectory->LatLon(itsSelectedLatLon);
  theTrajectory->Time(itsSelectedTime);
  theTrajectory->TimeStepInMinutes(itsSelectedTimeStepInMinutes);
  theTrajectory->TimeLengthInHours(itsSelectedTimeLengthInHours);
  theTrajectory->PlumesUsed(fPlumesUsed);
  theTrajectory->PlumeProbFactor(itsSelectedPlumeProbFactor);
  theTrajectory->PlumeParticleCount(itsSelectedPlumeParticleCount);
  theTrajectory->StartLocationRangeInKM(itsSelectedStartLocationRangeInKM);
  theTrajectory->StartTimeRangeInMinutes(itsSelectedStartTimeRangeInMinutes);
  if (!fKeepLevelSettings)
  {
    theTrajectory->PressureLevel(itsSelectedPressureLevel);
    theTrajectory->StartPressureLevelRange(itsSelectedStartPressureLevelRange);
  }
  theTrajectory->Direction(itsSelectedDirection);
  theTrajectory->Isentropic(fSelectedTrajectoryIsentropic);
  theTrajectory->CalcTempBalloonTrajectories(fCalcTempBalloonTrajectors);
  theTrajectory->TempBalloonTrajectorSettings(itsTempBalloonTrajectorSettings);
}

const NFmiTimeBag& NFmiTrajectorySystem::TrajectoryViewTimeBag()
{
  if (fTrajectoryViewTimeBagDirty)
  {
    CalculateTrajectoryViewTimeBag();
    fTrajectoryViewTimeBagDirty = false;
  }
  return itsTrajectoryViewTimeBag;
}

void NFmiTrajectorySystem::TrajectoryViewTimeBag(const NFmiTimeBag &newTimeBag)
{
  itsTrajectoryViewTimeBag = newTimeBag;
  fTrajectoryViewTimeBagDirty = false;
}

namespace
{
// time1 ei ole koskaan puuttuva, time2 voi olla puuttuva
bool LessThan(const NFmiMetTime &time1, const NFmiMetTime &time2)
{
  if (time2 == gMissingTime)
    return true;
  return time1 < time2;
}

// time1 ei ole koskaan puuttuva, time2 voi olla puuttuva
bool GreaterThan(const NFmiMetTime &time1, const NFmiMetTime &time2)
{
  if (time2 == gMissingTime)
    return true;
  return time1 > time2;
}
}  // namespace

void NFmiTrajectorySystem::CalculateTrajectoryViewTimeBag()
{
  NFmiMetTime firstTime(gMissingTime);
  NFmiMetTime lastTime(gMissingTime);
  NFmiMetTime fTime(gMissingTime);
  NFmiMetTime lTime(gMissingTime);
  auto it = itsTrajectories.begin();
  for (; it != itsTrajectories.end(); ++it)
  {
    fTime = (*it)->CalcPossibleFirstTime();
    if (::LessThan(fTime, firstTime))
      firstTime = fTime;
    lTime = (*it)->CalcPossibleLastTime();
    if (::GreaterThan(lTime, lastTime))
      lastTime = lTime;
  }
  if (firstTime != gMissingTime && lastTime != gMissingTime)
    itsTrajectoryViewTimeBag = NFmiTimeBag(firstTime, lastTime, 60);
  else
  {  // ei ollut aikoja, tehd‰‰n jonkunlainen default timebagi
    NFmiMetTime time1;
    NFmiMetTime time2;
    time2.ChangeByHours(6);
    itsTrajectoryViewTimeBag = NFmiTimeBag(time1, time2, 60);
  }
}

// theIndex on 0-pohjainen j‰rjestys luku
const NFmiTrajectory &NFmiTrajectorySystem::Trajectory(int theIndex) const
{
  static const NFmiTrajectory dummy;
  if (static_cast<int>(itsTrajectories.size()) > theIndex)
    return *(itsTrajectories[theIndex].get());
  return dummy;
}

void NFmiTrajectorySystem::Write(std::ostream &os) const
{
  os << "// NFmiTrajectorySystem::Write..." << '\n';

  os << "// version number" << '\n';
  itsCurrentVersionNumber =
      itsLatestVersionNumber;  // aina kirjoitetaan viimeisell‰ versio numerolla
  os << itsCurrentVersionNumber << '\n';

  os << "// Container<Trajectories>" << '\n';
  NFmiDataStoringHelpers::WriteContainer(itsTrajectories, os, std::string("\n"));

  os << "// Selected-LatLon" << '\n';
  os << itsSelectedLatLon << '\n';

  NFmiMetTime usedViewMacroTime = NFmiDataStoringHelpers::GetUsedViewMacroTime();
  os << "// selected time with utc hour + minute + day shift to current day" << '\n';
  NFmiDataStoringHelpers::WriteTimeWithOffsets(usedViewMacroTime, itsSelectedTime, os);

  os << "// Selected-Producer" << '\n';
  os << itsSelectedProducer << '\n';

  os << "// SelectedDataType + SelectedTimeStepInMinutes + SelectedTimeLengthInHours" << '\n';
  os << itsSelectedDataType << " " << itsSelectedTimeStepInMinutes << " "
     << itsSelectedTimeLengthInHours << '\n';

  os << "// SelectedPlumeProbFactor + SelectedPlumeParticleCount" << '\n';
  os << itsSelectedPlumeProbFactor << " " << itsSelectedPlumeParticleCount << '\n';

  os << "// SelectedStartLocationRangeInKM + SelectedPressureLevel + "
        "SelectedStartPressureLevelRange"
     << '\n';
  os << itsSelectedStartLocationRangeInKM << " " << itsSelectedPressureLevel << " "
     << itsSelectedStartPressureLevelRange << '\n';

  os << "// SelectedDirection + SelectedStartTimeRangeInMinutes" << '\n';
  os << static_cast<int>(itsSelectedDirection) << " " << itsSelectedStartTimeRangeInMinutes
     << '\n';

  os << "// PlumesUsed + TrajectoryViewOn + ShowTrajectoryArrows + ShowTrajectoryAnimationMarkers "
        "+ SelectedTrajectoryIsentropic + ShowTrajectoriesInCrossSectionView + UseMapTime"
     << '\n';
  os << fPlumesUsed << " " << fTrajectoryViewOn << " " << fShowTrajectoryArrows << " "
     << fShowTrajectoryAnimationMarkers << " " << fSelectedTrajectoryIsentropic << " "
     << fShowTrajectoriesInCrossSectionView << " " << fUseMapTime << '\n';

  os << itsTempBalloonTrajectorSettings << '\n';

  os << "// CalcTempBalloonTrajectors" << '\n';
  os << fCalcTempBalloonTrajectors << '\n';

  NFmiDataStoringHelpers::NFmiExtraDataStorage extraData;  // lopuksi viel‰ mahdollinen extra data
  // Kun tulee uusia muuttujia, tee t‰h‰n extradatan t‰yttˆ‰, jotta se saadaan talteen tiedopstoon
  // siten ett‰
  // edelliset versiot eiv‰t mene solmuun vaikka on tullut uutta dataa.
  os << "// possible extra data" << '\n';
  os << extraData;

  if (os.fail())
    throw std::runtime_error("NFmiTrajectorySystem::Write failed");
}

void NFmiTrajectorySystem::Read(std::istream &is)
{  // toivottavasti olet poistanut kommentit luettavasta streamista!!

  is >> itsCurrentVersionNumber;
  if (itsCurrentVersionNumber > itsLatestVersionNumber)
    throw std::runtime_error(
        "NFmiTrajectorySystem::Read failed the version number war newer than program can handle.");

  if (is.fail())
    throw std::runtime_error("NFmiTrajectorySystem::Read failed");

  itsTrajectories.clear();
  std::vector<std::shared_ptr<NFmiTrajectory> >::size_type ssize = 0;
  is >> ssize;
  for (std::vector<std::shared_ptr<NFmiTrajectory> >::size_type i = 0; i < ssize; i++)
  {
    std::shared_ptr<NFmiTrajectory> tmp(std::make_shared<NFmiTrajectory>());
    is >> tmp;
    itsTrajectories.push_back(tmp);
  }

  if (is.fail())
    throw std::runtime_error("NFmiTrajectorySystem::Read failed");
  is >> itsSelectedLatLon;

  // time with utc hour + day shift to current day
  NFmiMetTime usedViewMacroTime = NFmiDataStoringHelpers::GetUsedViewMacroTime();
  NFmiDataStoringHelpers::ReadTimeWithOffsets(usedViewMacroTime, itsSelectedTime, is);

  is >> itsSelectedProducer;
  is >> itsSelectedDataType >> itsSelectedTimeStepInMinutes >> itsSelectedTimeLengthInHours;
  is >> itsSelectedPlumeProbFactor >> itsSelectedPlumeParticleCount;
  is >> itsSelectedStartLocationRangeInKM >> itsSelectedPressureLevel >>
      itsSelectedStartPressureLevelRange;
  int tmpValue = 0;
  is >> tmpValue >> itsSelectedStartTimeRangeInMinutes;
  itsSelectedDirection = static_cast<FmiDirection>(tmpValue);

  fTrajectoryViewTimeBagDirty = true;  // trajektori timebagi pit‰‰ laskea uudestaan

  is >> fPlumesUsed >> fTrajectoryViewOn >> fShowTrajectoryArrows >>
      fShowTrajectoryAnimationMarkers >> fSelectedTrajectoryIsentropic >>
      fShowTrajectoriesInCrossSectionView >> fUseMapTime;

  if (is.fail())
    throw std::runtime_error("NFmiTrajectorySystem::Read failed");
  is >> itsTempBalloonTrajectorSettings;

  is >> fCalcTempBalloonTrajectors;

  if (is.fail())
    throw std::runtime_error("NFmiTrajectorySystem::Read failed");
  NFmiDataStoringHelpers::NFmiExtraDataStorage extraData;  // lopuksi viel‰ mahdollinen extra data
  is >> extraData;
  // T‰ss‰ sitten otetaaan extradatasta talteen uudet muuttujat, mit‰ on mahdollisesti tullut
  // eli jos uusia muutujia tai arvoja, k‰sittele t‰ss‰.

  if (is.fail())
    throw std::runtime_error("NFmiTrajectorySystem::Read failed");

  itsCurrentVersionNumber = itsLatestVersionNumber;  // aina jatketaan viimeisell‰ versio numerolla
}

void NFmiTrajectorySystem::Init(const NFmiTrajectorySystem &theOther)
{
  itsTrajectories = theOther.itsTrajectories;
  itsSelectedLatLon = theOther.itsSelectedLatLon;
  itsSelectedTime = theOther.itsSelectedTime;
  itsSelectedProducer = theOther.itsSelectedProducer;
  itsSelectedDataType = theOther.itsSelectedDataType;
  itsSelectedTimeStepInMinutes = theOther.itsSelectedTimeStepInMinutes;
  itsSelectedTimeLengthInHours = theOther.itsSelectedTimeLengthInHours;
  itsSelectedPlumeProbFactor = theOther.itsSelectedPlumeProbFactor;
  itsSelectedPlumeParticleCount = theOther.itsSelectedPlumeParticleCount;
  itsSelectedStartLocationRangeInKM = theOther.itsSelectedStartLocationRangeInKM;
  itsSelectedPressureLevel = theOther.itsSelectedPressureLevel;
  itsSelectedStartPressureLevelRange = theOther.itsSelectedStartPressureLevelRange;
  itsSelectedDirection = theOther.itsSelectedDirection;
  itsSelectedStartTimeRangeInMinutes = theOther.itsSelectedStartTimeRangeInMinutes;
  fTrajectoryViewTimeBagDirty = true;

  fPlumesUsed = theOther.fPlumesUsed;
  fTrajectoryViewOn = theOther.fTrajectoryViewOn;
  fShowTrajectoryArrows = theOther.fShowTrajectoryArrows;
  fShowTrajectoryAnimationMarkers = theOther.fShowTrajectoryAnimationMarkers;
  fSelectedTrajectoryIsentropic = theOther.fSelectedTrajectoryIsentropic;
  fShowTrajectoriesInCrossSectionView = theOther.fShowTrajectoriesInCrossSectionView;
  fUseMapTime = theOther.fUseMapTime;

  itsTempBalloonTrajectorSettings = theOther.itsTempBalloonTrajectorSettings;
  fCalcTempBalloonTrajectors = theOther.fCalcTempBalloonTrajectors;
}

// tallettaa kaikki trajektorit XML formaattiin haluttuun tiedostoon
bool NFmiTrajectorySystem::SaveXML(const std::string &theFileName)
{
  if (theFileName.empty())
    throw std::runtime_error(std::string("trajectory save failed, empty filename given."));

  if (!itsTrajectories.empty())
  {
    std::vector<std::shared_ptr<NFmiTrajectory> > &trajectories = this->itsTrajectories;
    std::string xmlStr;
    // 1. Kirjoitetaan hederi XML-tiedostoon
    xmlStr += "<?xml version=\"1.0\" encoding=\"ISO-8859-1\" standalone=\"yes\"?>\n";
    xmlStr += "<fmitrajectory>\n";
    xmlStr += "<header>\n";
    xmlStr += "<time>\n";

    NFmiMetTime metTime(1);
    NFmiTime localTime = metTime.CorrectLocalTime();

    xmlStr += (char *)localTime.ToStr(
        "YYYYMMDDHHmm");  // Miten t‰h‰n saa minuutit ja ehk‰ paikalliseksi??
    xmlStr += "\n</time>\n";

    xmlStr += "<legendtext>\n";  // Ja t‰m‰ pit‰isi napata kuvaruudulta
    xmlStr += itsLastTrajectoryLegendStr;
    xmlStr += "\n</legendtext>\n";
    xmlStr += "</header>\n";

    xmlStr += "<data>\n";  // Tulostetaan trajektoridatapisteet trajektori kerrallaan
    xmlStr += "<trajectories>\n";

    auto it = trajectories.begin();

    for (; it != trajectories.end(); ++it)
    {
      xmlStr += (*it).get()->ToXMLStr();
    }

    // 4. Kirjoitetaan loppurimpsut XML-tiedostoon
    xmlStr += "</trajectories>\n";
    xmlStr += "</data>\n";
    xmlStr += "</fmitrajectory>\n";

    std::ofstream out(theFileName.c_str());
    if (out)
    {
      out << xmlStr << '\n';
    }
    else
      throw std::runtime_error(std::string("trajectory save failed, cannot create file:\n") +
                               theFileName);

    return true;
  }
  return false;
}

std::string NFmiTrajectory::ToXMLStr()
{
  std::string xmlStr;
  // 2. Kirjoitetaan Pƒƒtrajektori
  NFmiSingleTrajector mainTrajector(MainTrajector());

  int TimeStepInMinutes(itsTimeStepInMinutes);
  NFmiProducer Producer(itsProducer);
  FmiDirection Direction(itsDirection);

  xmlStr += mainTrajector.ToXMLStr(TimeStepInMinutes, Producer, Direction);

  // 3. Kirjoitetaan trajektoriLAUMA
  NFmiString newName = "H_" + Producer.GetName();
  NFmiProducer newProducer(Producer.GetIdent(), newName);

  if (PlumesUsed())
  {
    const std::vector<std::shared_ptr<NFmiSingleTrajector> > &plumes = PlumeTrajectories();
    auto it = plumes.begin();
    for (; it != plumes.end(); ++it)
      xmlStr += (*it).get()->ToXMLStr(TimeStepInMinutes, newProducer, Direction);
  }

  return xmlStr;
}
namespace
{
std::string Point2XML(const NFmiPoint &thePoint)
{
  std::string str;

  str += (char *)NFmiValueString::GetStringWithMaxDecimalsSmartWay(thePoint.Y(), 2);

  str += " ";
  str += (char *)NFmiValueString::GetStringWithMaxDecimalsSmartWay(thePoint.X(), 2);
  str += " ";

  return str;
}

std::string MakeValueStr(float theValue,
                                int theDecimalCount,
                                const std::string &wantedMissingStr)
{
  if (theValue == kFloatMissing)
    return wantedMissingStr;
  return (char *)NFmiValueString::GetStringWithMaxDecimalsSmartWay(theValue, theDecimalCount);
}
}  // namespace

std::string NFmiSingleTrajector::ToXMLStr(int TimeStepInMinutes,
                                          const NFmiProducer& Producer,
                                          FmiDirection Direction)
{
  std::string str;

  str += "<producer>\n";  // Tarkista, koska t‰m‰ puutuu VAX-versiosta, mutta voisi olla looginen
  str += (char *)Producer.GetName();
  str += "\n</producer>\n";

  if (Direction == kForward)
    str += "<trajectory direction=\"+1\">\n";
  else if (Direction == kBackward)
  {
    str += "<trajectory direction=\"-1\">\n";
    TimeStepInMinutes = -TimeStepInMinutes;
  }

  str += "<points>\n";

  NFmiMetTime tmpTime(itsStartTime);
  tmpTime.SetTimeStep(1);

  size_t ssize = itsPoints.size();
  for (size_t i = 0; i < ssize; i++)
  {
    str += "<point> <time> ";
    str += (char *)tmpTime.ToStr("YYYYMMDDHHmm");
    str += " </time> <location type=\"4\">  ";
    const NFmiPoint &latlon = itsPoints[i];

    str += ::Point2XML(latlon);
    // pit‰isikˆh‰n olla metodina paineen kirjailu. Ainakin sitten kun saadaan metrinen korkeus
    // mukaan
    // a 2D trajectory (single level data) has no pressures or heights
    float P = (i < itsPressures.size() ? itsPressures[i] : kFloatMissing);
    str += ::MakeValueStr(P, 2, "-999.0");

    float zValue = (i < itsHeightValues.size() ? itsHeightValues[i] : kFloatMissing);
    str += " ";
    str += ::MakeValueStr(zValue, 2, "-999.0");  // HUOM! t‰h‰n tulee korkeus metrein‰
    str += " ";

    str += "</location> </point>\n";
    tmpTime.ChangeByMinutes(TimeStepInMinutes);
  }
  str += "</points>\n";
  str += "</trajectory>\n";

  return str;
}

// S‰‰det‰‰n kaikki aikaa liittyv‰t jutut parametrina annettuun aikaan, ett‰ SmartMet s‰‰tyy
// ladattuun CaseStudy-dataan mahdollisimman hyvin.
void NFmiTrajectorySystem::SetCaseStudyTimes(const NFmiMetTime &theCaseStudyTime)
{
  if (!itsTrajectories.empty())
  {
    long diffInMinutes = theCaseStudyTime.DifferenceInMinutes(itsTrajectories[0]->Time());
    for (auto& itsTrajectorie : itsTrajectories)
    {
      NFmiMetTime newTime = itsTrajectorie->Time();
      newTime.ChangeByMinutes(diffInMinutes);
      itsTrajectorie->Time(newTime);
      itsTrajectorie->Calculated(false);
    }
  }
  itsSelectedTime = theCaseStudyTime;
  fTrajectoryViewTimeBagDirty = true;
}
