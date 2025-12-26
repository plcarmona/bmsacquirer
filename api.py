# --- coding: utf-8 ---
from fastapi import FastAPI, HTTPException
from pydantic import BaseModel
import sqlite3
from datetime import datetime
import os
import time 
app = FastAPI(title="BMS Data Logger")

# Modelo Pydantic para validar el JSON entrante del ESP32
class BmsData(BaseModel):
    pack_voltage: float
    pack_current: float
    remaining_capacity: float
    soc: int
    temperatures: list[float]  # Lista de temps (hasta 4)
    cell_voltages: list[float]  # Lista de voltajes de celdas
    device_name: str = ""       # Opcional, del comando HW

# Conexión a SQLite (crea la DB si no existe)
DB_FILE = "bms_data.db"
conn = sqlite3.connect(DB_FILE)
cursor = conn.cursor()
cursor.execute('''
    CREATE TABLE IF NOT EXISTS logs (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        timestamp TEXT,
        pack_voltage REAL,
        pack_current REAL,
        remaining_capacity REAL,
        soc INTEGER,
        temp1 REAL,
        temp2 REAL,
        temp3 REAL,
        temp4 REAL,
        cell_voltages TEXT,  -- JSON string
        device_name TEXT
    )
''')
conn.commit()

@app.post("/api/log_bms")
async def log_bms(data: BmsData):
    try:
        timestamp = datetime.now().isoformat()
        
        # Preparar temps (rellenar con 0 si menos de 4)
        temps = data.temperatures + [0.0] * (4 - len(data.temperatures))
        
        # Voltajes de celdas como string JSON para la DB
        cells_str = str(data.cell_voltages)
        
        cursor.execute('''
            INSERT INTO logs (timestamp, pack_voltage, pack_current, remaining_capacity, soc,
                              temp1, temp2, temp3, temp4, cell_voltages, device_name)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ''', (timestamp, data.pack_voltage, data.pack_current, data.remaining_capacity, data.soc,
              temps[0], temps[1], temps[2], temps[3], cells_str, data.device_name))
        conn.commit()
        
        return {"status": "success", "message": "Datos registrados", "id": cursor.lastrowid}
    except Exception as e:
        raise HTTPException(status_code=500, detail=str(e))

@app.get("/api/logs")
async def get_logs(limit: int = 10):
    cursor.execute("SELECT * FROM logs ORDER BY id DESC LIMIT ?", (limit,))
    rows = cursor.fetchall()
    logs = []
    for row in rows:
        logs.append({
            "id": row[0],
            "timestamp": time.time(),
            "pack_voltage": row[2],
            "pack_current": row[3],
            "remaining_capacity": row[4],
            "soc": row[5],
            "temps": [row[6], row[7], row[8], row[9]],
            "cell_voltages": eval(row[10]),  # Convertir de string a lista
            "device_name": row[11]
        })
    return {"logs": logs}

# Cerrar DB al shutdown (opcional)
@app.on_event("shutdown")
def shutdown_event():
    conn.close()

if __name__ == "__main__":
    import uvicorn
    uvicorn.run(app, host="0.0.0.0", port=8000)
