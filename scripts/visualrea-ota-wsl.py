"""Pass Windows shell arguments to an OTA tool running inside WSL."""

import ntpath
import subprocess
import sys


def linux_argument(wsl: list[str], argument: str) -> str:
    if ntpath.isabs(argument) and ntpath.splitdrive(argument)[0]:
        result = subprocess.run(
            [*wsl, "/usr/bin/wslpath", "-a", "-u", argument],
            check=True,
            stdout=subprocess.PIPE,
            encoding="utf-8",
        )
        return result.stdout.rstrip("\r\n")
    if argument.startswith((".\\", "..\\")):
        return argument.replace("\\", "/")
    return argument


def main() -> int:
    distro, tool, *arguments = sys.argv[1:]
    wsl = ["wsl.exe", "-d", distro, "--exec"]
    try:
        linux_arguments = [linux_argument(wsl, argument) for argument in arguments]
    except subprocess.CalledProcessError as error:
        print("No se pudo convertir una ruta de Windows para WSL.", file=sys.stderr)
        return error.returncode
    return subprocess.call([*wsl, tool, *linux_arguments])


if __name__ == "__main__":
    sys.exit(main())
