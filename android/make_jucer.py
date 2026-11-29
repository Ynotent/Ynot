#!/usr/bin/env python3
"""Writes android/Ynot.jucer for JUCE's Projucer, which generates the Android Studio project.

JUCE's CMake API doesn't target Android, so the Android app is built from a Projucer project
that lists the same sources as app/CMakeLists.txt (generated here, so it never drifts).
    python3 android/make_jucer.py <path-to-JUCE> [version]
"""
import glob
import os
import sys
import xml.etree.ElementTree as ET

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
juce = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(root, "juce")
version = sys.argv[2] if len(sys.argv) > 2 else "0.0.0"
here = os.path.join(root, "android")
rel = lambda p: os.path.relpath(p, here)
# Header paths are written relative to Builds/Android (Projucer adds the app folder step).
appdir = os.path.join(here, "Builds", "Android")  # Projucer prefixes "../" for the app module
hdr = os.path.relpath(os.path.join(root, "core", "include"), appdir)

# Desktop/Apple-only sources stay out.
skip = {"MediaFoundationDecoder.cpp", "AppleAacEncoder.cpp", "VideoWriterWindows.cpp", "MovieReaderWindows.cpp", "LyricsRecognizer.cpp"}
app = sorted(p for p in glob.glob(os.path.join(root, "app/src/*.cpp")) if os.path.basename(p) not in skip)
core = sorted(glob.glob(os.path.join(root, "core/src/*.cpp")))

p = ET.Element("JUCERPROJECT", id="YNOTAN", name="Ynot", projectType="guiapp", version=version,
               companyName="Ynot", bundleIdentifier="com.ynot.app", cppLanguageStandard="20",
               displaySplashScreen="0", jucerFormatVersion="1",
               # What JUCE's CMake API adds for every target: the module settings, visible to our
               # sources too (they include module headers directly, not a JuceHeader.h).
               defines=" ".join(["JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "JUCE_WEB_BROWSER=0", "JUCE_USE_CURL=0",
                                 "JUCE_USE_MP3AUDIOFORMAT=1", "JUCE_PLUGINHOST_VST3=0", "JUCE_PLUGINHOST_AU=0",
                                 "JUCE_USE_ANDROID_OBOE=1"]))
main = ET.SubElement(p, "MAINGROUP", id="MAIN", name="Ynot")
n = 0
def add(group, path, compile=True, resource=False):
    global n
    n += 1
    ET.SubElement(group, "FILE", id="F%05d" % n, name=os.path.basename(path), compile="1" if compile else "0",
                  resource="1" if resource else "0", file=rel(path))
    return "F%05d" % n
g = ET.SubElement(main, "GROUP", id="GAPP", name="app")
for f in app:
    add(g, f)
g = ET.SubElement(main, "GROUP", id="GCORE", name="core")
for f in core:
    add(g, f)
g = ET.SubElement(main, "GROUP", id="GRES", name="resources")
add(g, os.path.join(root, "design/tokens.json"), compile=False, resource=True)
icon = add(g, os.path.join(root, "design/icon/ynot-icon-1024.png"), compile=False, resource=False)

modules = ["juce_core", "juce_events", "juce_data_structures", "juce_graphics", "juce_gui_basics",
           "juce_gui_extra", "juce_audio_basics", "juce_audio_devices", "juce_audio_formats",
           "juce_audio_processors", "juce_audio_utils"]
mods = ET.SubElement(p, "MODULES")
for m in modules:
    ET.SubElement(mods, "MODULE", id=m, showAllCode="1", useLocalCopy="0", useGlobalPath="0")

ex = ET.SubElement(p, "EXPORTFORMATS")
a = ET.SubElement(ex, "ANDROIDSTUDIO", targetFolder="Builds/Android", androidMinimumSDK="26",
                  androidTargetSDK="34", androidScreenOrientation="unspecified",
                  microphonePermissionNeeded="1", androidInternetNeeded="1", androidBluetoothNeeded="1",
                  androidEnableRemoteNotifications="0", androidExternalReadNeeded="1",
                  androidExternalWriteNeeded="0", bigIcon=icon, smallIcon=icon,
                  extraCompilerFlags="-fexceptions -frtti",
                  headerPath=hdr)
cfgs = ET.SubElement(a, "CONFIGURATIONS")
for debug, name in (("1", "Debug"), ("0", "Release")):
    ET.SubElement(cfgs, "CONFIGURATION", isDebug=debug, name=name, androidArchitectures="arm64-v8a x86_64",
                  optimisation="3" if debug == "0" else "1", headerPath=hdr)
paths = ET.SubElement(a, "MODULEPATHS")
for m in modules:
    ET.SubElement(paths, "MODULEPATH", id=m, path=rel(os.path.join(juce, "modules")))

ET.SubElement(p, "JUCEOPTIONS", JUCE_WEB_BROWSER="0", JUCE_USE_CURL="0", JUCE_USE_MP3AUDIOFORMAT="1",
              JUCE_PLUGINHOST_VST3="0", JUCE_PLUGINHOST_AU="0", JUCE_USE_ANDROID_OBOE="1")
ET.indent(p)
out = os.path.join(here, "Ynot.jucer")
ET.ElementTree(p).write(out, encoding="UTF-8", xml_declaration=True)
print("wrote", out, "with", len(app) + len(core), "sources")
