import serial
import time

port = 'COM8'
baudrate = 115200
ser = serial.Serial(port, baudrate)
read_command = b'readlog\n'
clear_command = b'clearlog\n'
timeout = 10

def read_log():
    ser.write(read_command)
    now=time.time()
    line = b""
    while time.time()-now<timeout or line != b"":
        line = ser.read()
    return line.decode('utf-8',errors='ignore')
def clear_log():
    ser.write(clear_command)
    response = ser.readline()
    return response.decode('utf-8')
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        print("Usage: python main.py [read|clear]")
        sys.exit(1)
    command = sys.argv[1]
    if command == "read":
        log = read_log()
        print("Log Data:")
        print(log)
    elif command == "clear":
        response = clear_log()
        print("Clear Log Response:")
        print(response)
    else:
        print("Unknown command. Use 'read' or 'clear'.")
        

