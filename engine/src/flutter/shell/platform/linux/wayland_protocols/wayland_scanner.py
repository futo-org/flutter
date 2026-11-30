#!/usr/bin/env python3
#
# Copyright 2013 The Flutter Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import shutil
import subprocess
import sys


def main():
  parser = argparse.ArgumentParser(description='Generates the client code for a Wayland protocol.')
  parser.add_argument('--protocol', required=True, help='The protocol XML file.')
  parser.add_argument('--header', required=True, help='The client header to write.')
  parser.add_argument('--code', required=True, help='The marshalling code to write.')
  args = parser.parse_args()

  scanner = shutil.which('wayland-scanner')
  if scanner is None:
    sys.exit('wayland-scanner not found, install the Wayland development tools')

  subprocess.check_call([scanner, '--strict', 'client-header', args.protocol, args.header])
  subprocess.check_call([scanner, '--strict', 'private-code', args.protocol, args.code])


if __name__ == '__main__':
  main()
