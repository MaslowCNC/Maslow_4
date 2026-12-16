import subprocess
import filecmp, tempfile, shutil, os

# Thank you https://docs.platformio.org/en/latest/projectconf/section_env_build.html !

# os.devnull rather than subprocess.DEVNULL so the script also runs under Python 2
DEVNULL = open(os.devnull, "w")

gitFail = False
try:
    subprocess.check_call(["git", "status"], stdout=DEVNULL, stderr=DEVNULL)
except:
    gitFail = True

if gitFail:
    tag = "v4.x.x"
    rev = " (noGit)"
    url = " (noGit)"
else:
    # The rolling "nightly" tag (nightly.yml) is not a version: never describe a build by it.
    try:
        tag = (
            subprocess.check_output(["git", "describe", "--tags", "--abbrev=0", "--exclude", "nightly"], stderr=DEVNULL)
            .strip()
            .decode("utf-8")
        )
    except:
        tag = "v4.x.x"

    modified = (
        subprocess.check_output(["git", "status", "-uno", "-s"])
        .strip()
        .decode("utf-8")
    )
    dirty = "-dirty" if modified else ""

    # Check to see if the head commit exactly matches a tag.
    # If so, the revision is "release", otherwise it is BRANCH-COMMIT
    try:
        subprocess.check_call(["git", "describe", "--tags", "--exact", "--exclude", "nightly"], stdout=DEVNULL, stderr=DEVNULL)
        rev = dirty
    except:
        branchname = (
            subprocess.check_output(["git", "rev-parse", "--abbrev-ref", "HEAD"])
            .strip()
            .decode("utf-8")
        )
        revision = (
            subprocess.check_output(["git", "rev-parse", "--short", "HEAD"])
            .strip()
            .decode("utf-8")
        )
        rev = " (%s-%s%s)" % (branchname, revision, dirty)

    try:
        url = (
            subprocess.check_output(["git", "config", "--get", "remote.origin.url"])
            .strip()
            .decode("utf-8")
        )
    except:
        url = "None"

grbl_version = tag.replace('v','').rpartition('.')[0]
git_info = '%s%s' % (tag, rev)
git_url = url

# Maslow: VERSION_NUMBER from git describe --tags --always --dirty, with a
# compile warning for untagged builds.  Consumed by Maslow/Maslow.cpp.
FALLBACK_VERSION = "v1.0.0-unknown"
VERSION_NUMBER = FALLBACK_VERSION
compile_warning = ""
if not gitFail:
    try:
        VERSION_NUMBER = (
            subprocess.check_output(["git", "describe", "--tags", "--always", "--dirty", "--exclude", "nightly"], stderr=DEVNULL)
            .strip()
            .decode("utf-8")
        )
    except:
        pass  # Keep fallback value
    if "-" in VERSION_NUMBER and VERSION_NUMBER != FALLBACK_VERSION:
        compile_warning = '#warning "' + VERSION_NUMBER + ' is not a tagged version, this should not be a release"'

provisional = "FluidNC/src/version.cxx"
final = "FluidNC/src/version.cpp"
with open(provisional, "w") as fp:
    fp.write('const char* grbl_version = \"' + grbl_version + '\";\n')
    fp.write('const char* git_info     = \"' + git_info + '\";\n')
    fp.write('const char* git_url      = \"' + git_url + '\";\n')
    fp.write('const char* VERSION_NUMBER = \"' + VERSION_NUMBER + '\";\n')
    if compile_warning:
        fp.write(compile_warning + '\n')

if not os.path.exists(final):
    # No version.cpp so rename version.cxx to version.cpp
    os.rename(provisional, final)
elif not filecmp.cmp(provisional, final):
    # version.cxx differs from version.cpp so get rid of the
    # old .cpp and rename .cxx to .cpp
    os.remove(final)
    os.rename(provisional, final)
else:
    # The existing version.cpp is the same as the new version.cxx
    # so we can just leave the old version.cpp in place and get
    # rid of version.cxx
    os.remove(provisional)
