import json
import paho.mqtt.client as mqtt
import firebase_admin
from firebase_admin import credentials, db

# ===== Firebase setup =====
cred = credentials.Certificate("firebase_key.json")
firebase_admin.initialize_app(cred, {
    'databaseURL': 'https://power-moritoring-default-rtdb.firebaseio.com/'
})

# ===== MQTT callback for realtime data =====
def on_message(client, userdata, message):
    payload = message.payload.decode()
    print("Received from ESP:", payload)  # Print everything received

    try:
        data = json.loads(payload)
    except json.JSONDecodeError:
        print("JSON decode error")
        return

    device_id = data.get("deviceId", "unknown")

    # ===== Store realtime data (overwrite previous) =====
    ref_realtime = db.reference(f"iot_data/{device_id}")
    ref_realtime.set(data)

    # ===== Type 1 anomaly (local thresholds) =====
    if data.get("abnormal1"):
        ref_abnormal1 = db.reference(f"iot_abnormal1/{device_id}")
        ref_abnormal1.push({
            "timestamp": data.get("timestamp"),
            "voltage": data.get("voltage"),
            "current": data.get("current"),
            "power": data.get("power"),
            "pf": data.get("pf"),
            "energy": data.get("energy")
        })
        print(f"[Abnormal1] Alert stored for {device_id}")

# ===== MQTT Setup =====
client = mqtt.Client()
client.on_message = on_message

client.connect("localhost", 1883, 60)
client.subscribe("factory/energy")  # Realtime 2s data

print("Gateway running. Waiting for ESP32 data...")

client.loop_forever()

