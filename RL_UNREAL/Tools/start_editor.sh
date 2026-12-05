#!/bin/sh
# Start the editor (with UnrealMCP) and wait until the MCP socket answers.
powershell -c "if(-not (Get-Process UnrealEditor -EA SilentlyContinue)){Start-Process 'E:\Relocated\Engines\Epic\UE_5.7\Engine\Binaries\Win64\UnrealEditor.exe' -ArgumentList '\"E:\EL\RL_UNREAL\RL_UNREAL.uproject\"','-windowed','-ResX=1280','-ResY=720'}"
for i in $(seq 1 60); do python -c "import socket;socket.create_connection(('127.0.0.1',55557),2)" 2>/dev/null && { sleep 8; python "E:/EL/RL_UNREAL/Tools/editor_prep.py" >/dev/null; echo ready; exit 0; }; sleep 5; done
echo timeout; exit 1
