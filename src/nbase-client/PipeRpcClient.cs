using System;
using System.Collections.Concurrent;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;

namespace nbase_client
{
    /// <summary>
    /// JSON-RPC 2.0 client over named pipe with 4-byte big-endian length prefix framing.
    /// </summary>
    public class PipeRpcClient : IDisposable
    {
        private NamedPipeClientStream _pipe;
        private readonly string _pipeName;
        private readonly JavaScriptSerializer _serializer = new JavaScriptSerializer();
        private Thread _readThread;
        private volatile bool _running;
        private byte[] _headerBuffer = new byte[4];
        private int _nextId = 1;
        private readonly object _writeLock = new object();

        private readonly ConcurrentDictionary<long, TaskCompletionSource<RpcResponse>> _pendingRequests
            = new ConcurrentDictionary<long, TaskCompletionSource<RpcResponse>>();

        public event Action<string, object, long> OnRequest;    // method, params, id
        public event Action<string, object> OnNotification;    // method, params
        public event Action<string> OnLog;
        public event Action OnConnected;
        public event Action OnDisconnected;

        public bool IsConnected { get; private set; }

        public PipeRpcClient(string pipeName)
        {
            _pipeName = pipeName;
        }

        public bool Connect()
        {
            try
            {
                _pipe = new NamedPipeClientStream(".", _pipeName.Replace(@"\\.\pipe\", ""),
                                                   PipeDirection.InOut, PipeOptions.Asynchronous);
                _pipe.Connect(5000); // 5 second timeout
                IsConnected = true;

                _running = true;
                _readThread = new Thread(ReadLoop) { IsBackground = true };
                _readThread.Start();

                OnConnected?.Invoke();
                Log("Connected to named pipe: " + _pipeName);
                return true;
            }
            catch (Exception ex)
            {
                Log("Failed to connect: " + ex.Message);
                return false;
            }
        }

        public void Disconnect()
        {
            _running = false;
            IsConnected = false;
            try
            {
                _pipe?.Close();
            }
            catch { }
            OnDisconnected?.Invoke();
        }

        /// <summary>
        /// Send a JSON-RPC request and wait for response.
        /// </summary>
        public async Task<RpcResponse> SendRequestAsync(string method, object parameters)
        {
            long id = Interlocked.Increment(ref _nextId);
            var tcs = new TaskCompletionSource<RpcResponse>();
            _pendingRequests[id] = tcs;

            var request = new
            {
                jsonrpc = "2.0",
                method,
                @params = parameters,
                id
            };

            string json = _serializer.Serialize(request);
            SendFrame(json);
            Log($"[SEND] Request id={id} method={method}");

            return await tcs.Task.ConfigureAwait(false);
        }

        /// <summary>
        /// Send a JSON-RPC notification (no response expected).
        /// </summary>
        public void SendNotification(string method, object parameters)
        {
            var notification = new
            {
                jsonrpc = "2.0",
                method,
                @params = parameters
            };

            string json = _serializer.Serialize(notification);
            SendFrame(json);
            Log($"[SEND] Notification method={method}");
        }

        /// <summary>
        /// Send a JSON-RPC response.
        /// </summary>
        public void SendResponse(object result, long id)
        {
            var response = new
            {
                jsonrpc = "2.0",
                result,
                id
            };

            string json = _serializer.Serialize(response);
            SendFrame(json);
        }

        /// <summary>
        /// Send a JSON-RPC error response.
        /// </summary>
        public void SendError(int code, string message, long id)
        {
            var error = new
            {
                jsonrpc = "2.0",
                error = new { code, message },
                id
            };

            string json = _serializer.Serialize(error);
            SendFrame(json);
        }

        private void SendFrame(string json)
        {
            byte[] jsonBytes = Encoding.UTF8.GetBytes(json);
            byte[] lengthPrefix = new byte[4];
            WriteBE32(lengthPrefix, (uint)jsonBytes.Length);

            byte[] frame = new byte[4 + jsonBytes.Length];
            Buffer.BlockCopy(lengthPrefix, 0, frame, 0, 4);
            Buffer.BlockCopy(jsonBytes, 0, frame, 4, jsonBytes.Length);

            lock (_writeLock)
            {
                _pipe?.Write(frame, 0, frame.Length);
                _pipe?.Flush();
            }
        }

        private void ReadLoop()
        {
            try
            {
                while (_running && IsConnected)
                {
                    // Read 4-byte length header
                    if (!ReadExact(_headerBuffer, 0, 4))
                        break;

                    uint length = ReadBE32(_headerBuffer, 0);
                    if (length > 10 * 1024 * 1024) // 10MB max
                    {
                        Log("[ERROR] Frame too large: " + length);
                        break;
                    }

                    // Read the JSON body
                    byte[] bodyBuffer = new byte[length];
                    if (!ReadExact(bodyBuffer, 0, (int)length))
                        break;

                    string json = Encoding.UTF8.GetString(bodyBuffer);
                    HandleMessage(json);
                }
            }
            catch (Exception ex)
            {
                Log("[ERROR] Read loop exception: " + ex.Message);
            }
            finally
            {
                IsConnected = false;
                OnDisconnected?.Invoke();
                Log("[PIPE] Disconnected");
            }
        }

        private bool ReadExact(byte[] buffer, int offset, int count)
        {
            int totalRead = 0;
            while (totalRead < count)
            {
                int read = _pipe.Read(buffer, offset + totalRead, count - totalRead);
                if (read == 0) return false;
                totalRead += read;
            }
            return true;
        }

        private void HandleMessage(string json)
        {
            try
            {
                var msg = _serializer.Deserialize<RpcMessage>(json);

                if (msg.id != 0 && msg.method != null)
                {
                    // Incoming request
                    Log($"[RECV] Request id={msg.id} method={msg.method}");
                    OnRequest?.Invoke(msg.method, msg.@params, msg.id);
                }
                else if (msg.id != 0 && (msg.result != null || msg.error != null))
                {
                    // Response to our request
                    Log($"[RECV] Response id={msg.id}");
                    if (_pendingRequests.TryRemove(msg.id, out var tcs))
                    {
                        tcs.TrySetResult(new RpcResponse
                        {
                            Result = msg.result,
                            Error = msg.error,
                            Id = msg.id
                        });
                    }
                }
                else if (msg.method != null)
                {
                    // Notification
                    Log($"[RECV] Notification method={msg.method}");
                    OnNotification?.Invoke(msg.method, msg.@params);
                }
            }
            catch (Exception ex)
            {
                Log("[ERROR] Failed to parse message: " + ex.Message);
            }
        }

        private void Log(string msg)
        {
            OnLog?.Invoke(msg);
        }

        // Big-endian helpers
        private static void WriteBE32(byte[] buf, uint val)
        {
            buf[0] = (byte)((val >> 24) & 0xFF);
            buf[1] = (byte)((val >> 16) & 0xFF);
            buf[2] = (byte)((val >> 8) & 0xFF);
            buf[3] = (byte)(val & 0xFF);
        }

        private static uint ReadBE32(byte[] buf, int offset)
        {
            return ((uint)buf[offset] << 24) |
                   ((uint)buf[offset + 1] << 16) |
                   ((uint)buf[offset + 2] << 8) |
                   ((uint)buf[offset + 3]);
        }

        public void Dispose()
        {
            _running = false;
            try { _pipe?.Close(); } catch { }
            try { _pipe?.Dispose(); } catch { }
        }
    }

    // Message deserialization classes
    public class RpcMessage
    {
        public string jsonrpc { get; set; }
        public string method { get; set; }
        public object @params { get; set; }
        public object result { get; set; }
        public object error { get; set; }
        public long id { get; set; }
    }

    public class RpcResponse
    {
        public object Result { get; set; }
        public object Error { get; set; }
        public long Id { get; set; }
    }

    public class RpcError
    {
        public int code { get; set; }
        public string message { get; set; }
    }
}
